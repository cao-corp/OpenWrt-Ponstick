#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""omcid_exec_diff.py - TASKS #375: the omcid fidelity harness. PHASE 1 runs stock2's SHIPPED omcid on the host under
qemu-user with a fake GPON driver, feeds it real OLT OMCI frames, and compares its replies with the recording; PHASE 2
(--ours) runs OUR omcid (an instrumented build) through the SAME driver model and the SAME feed and diffs the two
daemons: the startup ioctl stream, every reply, every frame's ioctls. The daemon analogue of tools/vendor_exec_diff/.

    omcid_exec_diff.py --stock2 <rootfs> --cc <cross-gcc> (--recording <run-omci_trace.scrubbed.txt> | --hand)
                       [--lct] [--mib <template>] [--ours <build/mips/omcid_xdiff>] [--controls] [--max-frames N]
                       [--max-silent N] [--selftest-rc2 no-loop|no-pop] [--abi-dir D] [--debug-level 0-4]
                       [--trace-dec FILE] [--work DIR] [--keep] [--json OUT] [--strace] [--env-opens] [--quiet S]
                       [--frame-timeout S]
                       [--reload PKG.SECTION.OPTION=VALUE ... [--reload-via ubus|sighup] [--reload-only]] [--fallback]
                       [--ours-b <B build> [--ours-b-mutant SPEC] [--uci OPTION=VALUE ...]]   (README "two builds of OUR omcid")
    omcid_exec_diff.py --selftest-args       the argument refusals' known answers (--uci, --ours-b's trees); no qemu

HOW (README.md has the whole story, incl. the OBSTACLES O1-O9 each fix answers; every mechanism was MEASURED first):
  - The chroot = stock2's uClibc 0.9.33 ld.so + every library omcid NEEDs (lib/: libc libm libpthread librt libdl libgcc_s
    libuci libubus libubox libblobmsg_json; usr/lib: libjson-c libcli), the shipped omcid at its real path, the MIB
    template, /etc/config/{gpon,omci,network}, /etc/{passwd,group}, /dev/{onu0,optic0} as regular files, /dev/urandom as
    a regular file of fixed bytes, /dev/log (a datagram socket the runner reads: <tag>.syslog), /proc/mtd (a capture of
    the spare), /fix (fixtures, the feed), /out (records). Every program of a session runs in THE image box
    (tools/image_box.py through box_of(): bare, no PID namespace — the daemon keeps the started pid —, its own binfmt entry
    on qemu's 34Kf, a teardown a SIGKILL of the harness cannot skip); the daemon's box has its own network namespace with
    dummy netdevs exc / host / lct0 made before the chroot (host ip), its stdout on a pty.
  - Beside it: stock2's /sbin/ubusd in a box of its own on the same root, and on HOST threads the usock server (UsockServer)
    and a fake netifd on that ubusd (FakeNetifd) — stock2's omcid aborts its init without ubusd or the usock server; OUR
    omcid (dynamic musl since 2026-10-14: its loader + libraries put in by tools/omcid_runtime.py) reaches UCI in-process
    and netifd over libubus; /bin/sh is omsh.c (logs every command, answers fw_printenv from /fix/sh.map); OUR omcid reads
    the env in process (W906 F16) from /etc/fw_env.config's two image files, written from the same map.
  - lib_hook.so is a NO-OP stub whose only content is DT_NEEDED libcli.so.1: the BARE vendor daemon is measured.
  - THE DRIVER MODEL is omcidev_core.h (every arm cites the 7.5.1 mod_onu.ko: the 12-byte exchange header, the per-file
    event FIFO and its empty answer, the EVENT_ENABLE length check, the OMCI send, the typed and CLI arms), included by
    two fronts: omcidev.c (stock2: a freestanding .so injected by renaming omcid's DT_NEEDED libgcc_s.so.1 to the
    same-length libvxdf0.so.1; overrides open/close/ioctl/select) and omcidev_wrap.c (OURS: linked into a second build
    with -Wl,--wrap=open,close,ioctl,io_poll_one,poll - xdiff.mk, `omcid-xdiff-bin`). One record grammar.
  - The FEED: frames built from a recording's downstream requests (Get / MIB reset / MIB upload / MIB upload next / Get all
    alarms (next)), or the hand-built set (--hand). Lock-step: nothing is released before the startup ioctl stream is
    quiet; frame k only after the reply to frame k-1 was sent (matched by TCI) or a timeout, like an OLT waiting.
  - PHASE 1 comparison: each reply of stock2's omcid vs the RECORDED reply, on every field the recording's text fixes and
    every attribute value it prints - rendered by the recording's own decoder table (src/trace/trace_dec.c, parsed at
    run time). The recording was made on OUR image (lib_hook = omio, omcid.sh MIB patches).
  - PHASE 2 comparison (xdiff, one code path for stock2-vs-ours AND for its own controls): the startup GPON ioctl streams
    normalised (seq and fd numbers dropped, in-bytes cut to the 7.5.1 size_in of port_scoping/oracle_751/abi_*_751.json,
    a string request's tail after its NUL masked, addresses masked) as a multiset + per-request order + the first ordered
    divergence; every reply byte for byte outside VOLATILE attributes; each frame's ioctls. --controls adds stock2 vs a
    second stock2 run (must agree) and stock2 vs the LAN-port-0 mutant (must differ).

THE CONFIG-CHANGE STEP (TASKS #620, --reload with --ours): OUR omcid configures itself (no argv) in three sessions on the
same feed — `rl_old` (the configuration as it is), `rl_new` (the changed configuration from its start, on the DRIVER STATE
rl_old's exit left — mod_onu keeps its tables across a process; omcidev_core.h's opt-in persistence — and the PON line already
on: r653's process restart, which switched the line off and on BEFORE it started the new omcid) and `rl` (the
configuration as it is; after the feed the UCI edit + `ubus call omcid reload` or SIGHUP; the same feed again; then a reload
that changes nothing). The driver model keeps the line flag (omcidev_core.h THE LINE STATE). Compared: rl's second feed vs
rl_new (every reply, every frame's ioctls, the SIGTERM teardown and the driver state: a re-registered MIB must be a fresh
process's), rl's re-registration stream vs rl_old's teardown + rl_new's start-up (the in-process re-registration vs r653's
process restart; every one-sided call must match RELOAD_LEDGER, each entry with its cause, and every entry must occur), the
reload's evidence (the ubus reply, omcid.json's reregistrations / last_reload, the syslog line, the same pid), THE ORDER (no
FIO_LAN_PORT_ENABLE / _DISABLE / _CFG_SET between the line's SET 0 and SET 1, the rebuilt ME 11's enable after SET 1 — W795: mod_onu
refreshes a port's cached link status only with the line flag set; r654's order killed the host link), the no-change
reload (no driver call, no re-registration); the control (can FAIL): rl's second feed vs rl_old must differ when the change is
visible to the OLT (--reload of a reply-visible key, e.g. gpon.onu.omcc_version=162).

THE MIB BUILD FALLBACK (TASKS #666, --fallback with --ours; OMCID-FIX(mib build fallback)): OUR omcid configuring itself, a
template with ONE refused line (fallback_bad.ini: the --mib template whose ONU-G line sets attribute 5 to 1, limit 0..0 -> -7)
named by gpon.onu.mib_file, in four sessions on the same feed — `fb_ref` (the shipped defaults: every gpon.onu option deleted),
`fb_start` (the bad template from the start; after the feed a reload of the same settings, then a reload of the good template),
`fb_reload` (the good template; after the feed a reload of the bad one, then the feed again) and `fb_profile` (W1334 part M34: the
owner's PROFILE whose template is the bad one — a local profile document, its mib_text inline, named by gpon.onu.persona: a value
only the class's validator refuses, at the build, which the loader cannot judge). Checked: the start falls back
(the daemon reaches its loop, omcid.json mib_fallback {start, defaults, the line, -7}, ONE plain syslog line), its start-up enables
the host link's LAN port and the PON line (omci_api_start ran) and answers every request as fb_ref; the same refused settings
again cost no driver call and no re-registration (refused); the good template is adopted (ok, mib_fallback null); the reload of
the bad template is refused WITH the previous MIB rebuilt (reregistered, mib_fallback {reload, previous}, the last LAN-port call of
the step an ENABLE after the line came back on, no LAN-port call inside the line-off window) and the second feed answered as the
first; the profile's start falls back the same way (its loop, mib_fallback {start, defaults, persona:x_fbprof, -7}, ONE line,
every reply the defaults'). CONTROL: a build without the fallback fails the start (init failed) — run it with --ours <that build>.

THE ENV OPENS (TASKS #732, W1147, --env-opens with --ours --reload): OUR omcid reads its U-Boot variables from ONE env open
(one lock acquisition) per phase — the start (configuration, software images, the first MIB build), a reload's plan, a
re-registration's build, any other MIB build (omcid_main.c env_phase_begin). Counted on qemu's strace (the lock file's open
in omng_env.c, one per env open) of the config-change step's three sessions: rl_old and rl_new one each, rl = 1 + its later
builds + its two reload plans. Until W1147 each variable opened the env itself (10 opens at the hand feed's start). Mutants:
tools/omcid_exec_diff/fallback_mutants.py --set envopen.

THE RECORDING SETTING (W1011, --record-setting with --ours): gpon.onu.omci_record is read by OUR omcid at its start and at every
reload (omcid_main.c record_apply -> omcid_sys_log.c omcid_log_enable). Two sessions on the same feed, configuring themselves (no
argv): `rec_off` (omci_record '0' from the start) and `rec_rl` (the option absent = on; after the feed a reload that sets it to
'0', then the feed again). Checked on the recording each leaves (var/run/omci-ng/omci.log, src/common/omci_log.py): rec_off's
header says off and it holds NO record, with ONE "OMCI recording off" syslog line; rec_rl's holds the first feed (a record per
request and per answer at least) with recording on, and after the reload says off and holds not one record more, the line said
once. Mutants: tools/omcid_exec_diff/fallback_mutants.py --set record.

THE LOG TARGET (--log-target with --ours; OMCID-FIX(log target fallback)): omcid's service never depends on where its log goes
(omcid_main.c log_target_open, the ONE opener of the -l target at the start and at a reload). The requested target is made
unopenable by the box itself: gpon.onu.omci_log_to_console '1' and the root's dev/console a DIRECTORY (open: EISDIR). Two sessions
on the same feed, configuring themselves: `lt_start` (the console from the start; after the feed a reload onto the file
(omci_log_to_console '0' — the file already written: kept, not emptied), then dev/console made a regular file and a reload onto it
again, then the feed again) and `lt_rl` (the file from the start; after the feed a reload onto the unopenable console, then the
feed again). Checked: lt_start's daemon reaches its loop and answers every frame (stock2 exits there: "Can't open log file"),
ONE plain syslog line names /dev/console, its error and the file it writes instead, the file holds that line, omcid.json
log.target = the file with target_source default; the reload onto the file keeps the file's earlier lines and reports source uci;
the reload onto the openable console switches to it (log.target /dev/console, the reload's own line lands in dev/console);
lt_rl stays alive across its reload, ONE line, the file keeps the start's lines, log.target = the file (default), and the
second feed is answered. Mutants: tools/omcid_exec_diff/fallback_mutants.py --set logtarget.

EXIT: 0 every check passed; 1 a difference (a reply vs the recording, ours vs stock2, a request without a reply, a
control); 2 BROKEN PROBE: the image box cannot be set up (no binfmt/qemu, image_box.precheck), no toolchain/stock2 file; stock2's daemon never reached its loop or never read a
fed frame; --ours missing / not a big-endian MIPS musl ELF / not instrumented (no omcidev_wrap marker); OUR daemon never
opened a GPON device through the wrap, never reached its receive loop, or reached it and consumed no frame.

LIMITATIONS: qemu-user is NOT the kernel and the fixtures are NOT the driver: every typed read answers zeros unless a
fixture exists; the typed arm leaves hdr.length as passed (the driver sets size_out); a faulting user copy copies nothing
(the driver's __copy_user copies up to the fault). Only the request types the text can rebuild are fed. Timing is qemu's:
the OLT side is serialised, not the daemons' threads. README.md "LIMITATIONS" and "OPEN".
"""
import argparse, difflib, glob, json, os, pty, re, shutil, signal, socket, struct, subprocess, sys, tempfile, threading, time, types
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import omcid_runtime  # noqa: E402  (tools/omcid_runtime.py: OUR dynamic omcid's loader + libraries into a chroot)
import image_box  # noqa: E402  (tools/image_box.py: THE image box — every program of a session runs in it, W929)
IP = shutil.which("ip") or shutil.which("ip", path="/usr/sbin:/sbin:/usr/bin:/bin")
QCPU = os.environ.get("QEMU_CPU", "34Kf")
SHIM_NEEDED = b"libgcc_s.so.1\x00"
SHIM_INJECT = b"libvxdf0.so.1\x00"          # same length as SHIM_NEEDED: only the NEEDED string changes
# (W1289: + libcrypt / libz — the NEEDED of Huawei's official MA5671A omcid, md5 846f202e, the device ma5671a_own's daemon, run
#  as --stock2 <its rootfs>; stock2's rootfs carries both, its omcid does not load them)
LIBS = {"lib": ("ld-uClibc.so.0", "libc.so.0", "libgcc_s.so.1", "libm.so.0", "libpthread.so.0", "libdl.so.0", "librt.so.0",
                "libuci.so", "libubus.so", "libubox.so", "libblobmsg_json.so", "libcrypt.so.0"),
        "usr/lib": ("libjson-c.so.2", "libcli.so.1", "libz.so.1")}
OMCID = "opt/lantiq/bin/omcid"
OURS_PATH = "usr/sbin/omcid"                 # OUR omcid inside the chroot (argv: stock2's, or none with --ours-argv none)
# OUR omcid's argv modes: stock2 = the options stock2's gets · none = no argument (it configures itself from UCI) · omcc = `-o N`
# alone (the --omcc version on its command line, every other setting from UCI: W1334 part O6e (2), corpus_run --omcc-run)
OURS_ARGV_MODES = ("stock2", "none", "omcc")
# --ours-b: the reader that renders the two sides' recordings (this tree's build; checked before any session — W1334 T5.3: a
# missing one read "rc 1", a FAIL as if the renderings differed)
OMCI_TRACE_BIN = os.path.join(os.path.dirname(os.path.dirname(HERE)), "build", "mips", "omci_trace")
WRAP_MARKER = b"omcidev_wrap: TASKS #375 phase-2 instrumented omcid"   # omcidev_wrap.c's provenance string
NON_IOCTL = re.compile(r"^\d+ (OPEN|BACKEND|SELECT-WAIT) ")
DEFAULT_MIB = "data_1g_8q_us1280_ds512.ini"
PROC_NET_FIX = os.path.join(HERE, "..", "..", "src", "omcid", "test", "fixtures", "proc_net")   # W986: ME 135's files
# /proc/mtd as the spare showed it on 2026-10-09 (device_backup/spare/pre_491_stock2_2026-10-09/proc_mtd.txt): image0 is
# the booting "linux" slot. Kept inline so the harness needs no device_backup/ file.
PROC_MTD = ('dev:    size   erasesize  name\nmtd0: 00040000 00010000 "uboot"\nmtd1: 00080000 00010000 "uboot_env"\n'
            'mtd2: 00740000 00010000 "linux"\nmtd3: 001e0000 00010000 "kernel"\nmtd4: 00560000 00010000 "rootfs"\n'
            'mtd5: 00080000 00010000 "rootfs_data"\nmtd6: 00800000 00010000 "image1"\n')
# the U-Boot env keys omcid reads through `fw_printenv <key> 2>&-` (DATA: the stub log), valued as the spare's env dump
# device_backup/spare/spare_env_preasc0_20261013_150130.txt (image0 booting = committed_image 0, as PROC_MTD)
SH_MAP = {"fw_printenv image0_is_valid 2>&-": "image0_is_valid=1\n",
          "fw_printenv image1_is_valid 2>&-": "image1_is_valid=1\n",
          "fw_printenv committed_image 2>&-": "committed_image=0\n",
          "fw_printenv image0_version 2>&-": "image0_version=V8R017C00S201\n",
          "fw_printenv image1_version 2>&-": "image1_version=6BA1896SPE2C05\n"}
# W906 F16 (TASKS #658): OUR omcid reads the env IN PROCESS (src/common/omng_env.c through /etc/fw_env.config) — no fw_printenv
# child. Root writes the SAME variables as a redundant env image (two copies of UENV_SIZE bytes, CRC big-endian, flags 1 / 0,
# the unit's layout) beside the stub's sh.map, which stock2's popen still reads through /bin/sh.
UENV_SIZE = 0x10000


def env_of_sh(m):
    """{name: value} of sh.map lines `fw_printenv NAME 2>&-` -> `NAME=VALUE\\n` (what fw_printenv would print); an answer
    that is not NAME=... (an empty one: the variable absent) is left out"""
    out = {}
    for k, v in m.items():
        mk = re.fullmatch(r"fw_printenv (\S+) 2>&-", k)
        if mk and v.startswith(mk.group(1) + "="):
            out[mk.group(1)] = v[len(mk.group(1)) + 1:].rstrip("\n")
    return out


def env_image(env, flag):
    """one redundant U-Boot env copy: CRC-32 (big-endian, over the data area), the flag byte, `name=value\\0`... \\0"""
    data = b"".join(("%s=%s" % kv).encode("latin-1") + b"\0" for kv in sorted(env.items())) + b"\0"
    if len(data) > UENV_SIZE - 5:
        broken("the env image overflows %d bytes" % UENV_SIZE)
    data = data.ljust(UENV_SIZE - 5, b"\0")
    return struct.pack(">I", zlib.crc32(data) & 0xffffffff) + bytes([flag]) + data

# typed-ioctl READ fixtures (/fix/ior/<req>.bin; every other read answers zeros). Each value is a capture of a STOCK unit:
#  0x401c0461 FIO_GPE_CAPABILITY_GET, struct gpe_capability (28 B, 7 x be32: max_meter max_gpix max_eth_uni max_pots_uni
#             max_bridge_port hw_version device_type) = the live unit on stock 7.5.1, 2026-07-11
#             (port_scoping/oracle_751/live_dump_2026-07-11/datapath_full2.txt ===CAP===: 256 256 1 0 88 2594 4).
#             Zeros make omcid's PPTP UNI create fail "lport 0 >= defined lports 0" and the MIB init abort (O6).
#  0x400c0111 FIO_ONU_PORTMAP_GET, struct onu_portmap (12 B: u8 cnt_lport, u8 map[11]) = the live unit's `onu onupg`
#             (port_scoping/archive/2026-07_replan/wave9_tranche_32.md: cnt_lport=4 map="0 1 2 3 0 0 0 0 0 0 0").
#  0xc0340704 FIO_LAN_PORT_CFG_GET (in: u32 index; out: struct lan_port_cfg_751, 52 B = 13 fields, our DWARF) per index:
#             port 0 = stock2's `onu lanpcg 0` on the spare 2026-09-23 (port_scoping/boot_captures/readback_r536_r537/
#             stock_r536cmp.txt: pport=0 enable=1 mdio_dev_addr=-1 gmux_mode=4 mode=15 duplex_mode=1 flow_control_mode=4
#             speed_mode=5 tx/rx_clk_dly=0 max_frame_size=2000 lpi_enable=1 autoneg_mode=3 invtx=0 invrx=0); ports 1-3
#             all zero there (the zero default). Zeros for port 0 = "lan port 0 isn't configured yet" and stock2's omcid
#             leaves ME 11 (PPTP Ethernet UNI) 0x0101 OUT of the MIB upload (O9).
# the MUTATION controls (--mutant): which fixture the mutant session runs without, and what that is expected to break
MUTANTS = {"lanport": ((0xc0340704, 0), "no LAN port 0 config: stock2 leaves ME 11 out of the MIB (README O9) - a PPTP "
                       "template's upload changes; a VEIP template's does NOT (measured 2026-10-14: 0 replies change)"),
           "capability": (0x401c0461, "GPE_CAPABILITY_GET answered zeros (README O6: `lport 0 >= defined lports 0`); on a "
                          "VEIP template it changed nothing (measured 2026-10-14)"),
           "portmap": (0x400c0111, "ONU_PORTMAP_GET answered zeros (cnt_lport 0): stock2's init then FAILS (measured "
                       "2026-10-14 on a VEIP session: the mutant never reached its loop)"),
           "committed": ({"_sh": {"fw_printenv committed_image 2>&-": "committed_image=1\n"}},
                         "the U-Boot env answers committed_image=1 (the spare's is 0): ME 7's Is committed / Is active "
                         "flip in every template's MIB upload - the template-independent control")}
IOR_FIXTURES = {
    0x401c0461: struct.pack(">7I", 256, 256, 1, 0, 88, 2594, 4),
    0x400c0111: bytes([4, 0, 1, 2, 3, 0, 0, 0, 0, 0, 0, 0]),
    (0xc0340704, 0): struct.pack(">IIiIIIIIBBHIIII", 0, 1, -1, 4, 15, 1, 4, 5, 0, 0, 2000, 1, 3, 0, 0),
}

FAILS, PASSES = [], []
TT = None                                   # the TraceTable, loaded in main()


def check(name, cond, detail=""):
    (PASSES if cond else FAILS).append(name)
    print("%s %s%s" % ("ok  " if cond else "FAIL", name, (" -- " + str(detail)) if (detail and not cond) else ""))
    return cond


def broken(msg):
    print("omcid_exec_diff: BROKEN PROBE: " + msg)
    sys.exit(2)



_QPIN = []


def strace_qemu():
    """W1248: the qemu-mips-static of a QEMU_STRACE daemon run — port_scoping/scripts/qemu_strace_pin.sh's pinned 8.2.2. Arch's
    qemu 11.1.2 crashes inside its own syscall tracer on a traced sendto ("QEMU internal SIGSEGV {code=ACCERR, addr=0x40000000}" in
    rl_old.stderr: our omcid's first syslog line) and the session left no driver state (r682's bless, test-omcid-envopen); the
    same crash the sfp_i2c sandbox's traced rows met (sbx_diff.qstrace_qemu). Missing or unverified = BROKEN PROBE, never the
    host's qemu in its place."""
    if not _QPIN:
        top = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
        r = subprocess.run([os.path.join(top, "port_scoping", "scripts", "qemu_strace_pin.sh"), "--path"], capture_output=True,
                           text=True)
        if r.returncode != 0 or not os.access(r.stdout.strip(), os.X_OK):
            broken("a traced (--strace / --env-opens) session needs the pinned qemu — run port_scoping/scripts/qemu_strace_pin.sh "
                   "(%s)" % r.stderr.strip()[:200])
        _QPIN.append(r.stdout.strip())
    return _QPIN[0]


def box_of(R, netns=False, qemu=None):
    """THE image box (tools/image_box.py; W929, TASKS #658 F-BOX) on a session root R: bare (R has no busybox — /bin/sh is the
    omsh stub — so a program + its arguments are chroot'ed directly, with exactly the caller's environment); no PID namespace
    (the program keeps the started pid: the pid the harness samples and signals, SIGTERM by its default action); no /proc
    mount (R's own proc/mtd and proc/driver/onu are fixtures) and R's /dev files as they are (dev/null and dev/urandom are
    regular fixture files); netns: its own network namespace (the daemon's: dummy netdevs made by `pre`). Teardown: the box's
    PR_SET_PDEATHSIG, so a harness killed by any signal leaves no daemon behind."""
    try:
        return image_box.ImageBox(R, root=R, binds=(), bare=True, pidns=False, proc=False, host_devs=(), fixed_urandom=False,
                                  passwd=False, netns=netns, qemu=qemu)
    except image_box.BoxBroken as e:
        broken("the image box: %s" % e)


def run_in(R, argv, env, timeout, input=None):
    """one program of session root R to its end, in box_of(R) -> CompletedProcess (bytes); a timeout ends the program and
    raises subprocess.TimeoutExpired as subprocess.run did"""
    r = box_of(R).run(list(argv), env=env, timeout=timeout, input=input, text=False)
    if r.returncode is None:
        raise subprocess.TimeoutExpired(argv, timeout, r.stdout, r.stderr)
    return r

# W929 (TASKS #658): the MIB template a recording's OWN report names. A corpus run on the default PPTP template fed the VEIP
# sessions (data_1v_8q.ini on the unit) to a PPTP MIB: ~200 UNEXPLAINED in their stock2-vs-recording column (2026-10-25)
MIB_NAMED = re.compile(r'Use OMCI mib file: (?:\S*/)?([\w.-]+\.ini)|"mib":\{"template":"([\w.-]+\.ini)"')


def report_templates(rec):
    """the templates the tester's report beside recording `rec` names as the one omcid RAN — omcid's start line `Use OMCI mib
    file: …/T.ini` (stock2's and ours) and our omcid's document (`"mib":{"template":"T.ini"`: an in-process switch — config_onu's
    uni_type re-registration — logs no start line; DATA 2026-10-23_r660_daniil_veip: the syslog names the PPTP start, the tick
    snapshots the VEIP MIB after the switch) — in the logger's syslog capture (run-syslog), the unit's logread
    (system-logread) and the tick snapshots (NNNN), all *.scrubbed.txt. NOT BUILD's `omci.default.mib_file` (the UCI default,
    not what ran: every VEIP report carries the PPTP default there) nor derived files (logread_check.out).
    -> [(template, [file names naming it])] in first-seen order"""
    d = os.path.dirname(os.path.abspath(rec))
    files = ["run-syslog.scrubbed.txt", "system-logread.scrubbed.txt"] + \
        sorted(f for f in os.listdir(d) if re.fullmatch(r"\d{4}\.scrubbed\.txt", f))
    out = {}
    for f in files:
        try:
            text = open(os.path.join(d, f), errors="replace").read()
        except OSError:
            continue
        for m in MIB_NAMED.finditer(text):
            t = m.group(1) or m.group(2)
            if f not in out.setdefault(t, []):
                out[t].append(f)
    return list(out.items())


def template_for(a):
    """(template, why) for a run without --mib / --mib-file: the one the recording's report names (report_templates); BROKEN
    when it names two (the recording may hold sessions of either) or one stock2 has no copy of; DEFAULT_MIB when it names none
    or there is no recording (--hand, --from-mib alone) — each said in `why`"""
    if a.hand or not a.recording:
        return DEFAULT_MIB, "the default (no recording to name one: %s)" % (
            "--hand" if a.hand else "--from-mib" if a.from_mib else "none given")
    names = report_templates(a.recording)
    if not names:
        return DEFAULT_MIB, ("the default: the report beside the recording names none (no `Use OMCI mib file:` line or "
                             "omcid.json template in %s's run-syslog / system-logread / NNNN snapshots)"
                             % os.path.dirname(os.path.abspath(a.recording)))
    if len(names) > 1:
        broken("the report beside %s names %d MIB templates (%s): the recording may hold sessions of either — give --mib T "
               "or --mib-file F" % (a.recording, len(names), "; ".join("%s in %s" % (t, ", ".join(fs)) for t, fs in names)))
    t, fs = names[0]
    if not os.path.isfile(os.path.join(a.stock2, "etc/mibs", t)):
        broken("the report beside %s names %s, which --stock2 has no copy of (etc/mibs): give --mib-file" % (a.recording, t))
    return t, "named by the recording's own report (%s)" % ", ".join(fs)


def run_ck(cmd, env=None):
    r = subprocess.run(cmd, capture_output=True, text=True, env=env)
    if r.returncode:
        broken("command failed (%s): %s" % (" ".join(cmd), (r.stderr or r.stdout).strip()[:400]))
    return r.stdout


# ------------------------------------------------------------------ OMCI frames ---------------------------------
def _crc_table():
    t = []
    for i in range(256):
        c = i << 24
        for _ in range(8):
            c = ((c << 1) ^ 0x04C11DB7) if c & 0x80000000 else (c << 1)
        t.append(c & 0xffffffff)
    return t


CRC_T = _crc_table()


def crc32_i363(data):
    """ITU-T I.363.5 (AAL5) CRC-32: MSB first, init and final XOR 0xffffffff (as 4.5.0 omci_api_calc_checksum_crc32_i363)"""
    c = 0xffffffff
    for b in data:
        c = ((c << 8) & 0xffffffff) ^ CRC_T[((c >> 24) ^ b) & 0xff]
    return c ^ 0xffffffff


def baseline(tci, action, cls, inst, content=b"", mic=True, bad_mic=False, ar=True):
    """a 48-byte baseline request: TCI, MT (AR=1 unless ar=False, DB=AK=0), device 0x0a, ME class/instance, 32 content bytes,
    the trailer 00 00 00 28 (CPCS-UU, CPI, length 40), the MIC over bytes 0..43"""
    body = struct.pack(">HBBHH", tci, (0x40 if ar else 0) | action, 0x0A, cls, inst) + content.ljust(32, b"\0")[:32]
    body += b"\x00\x00\x00\x28"
    crc = crc32_i363(body) if mic else 0
    if bad_mic:
        crc ^= 0x00000001
    return body + struct.pack(">I", crc)


ACT = {"Create": 4, "Delete": 6, "Set": 8, "Get": 9, "Get all alarms": 11, "Get all alarms next": 12, "MIB upload": 13,
       "MIB upload next": 14, "MIB reset": 15, "Test": 18, "Synchronize time": 24, "Get next": 26, "Get current data": 28}
ACT_NAME = {v: k for k, v in ACT.items()}
ACT_NAME.update({16: "Alarm", 17: "AVC", 27: "Test result"})

# ------------------------------------------------------------------ the recording's own attribute renderer ------
class TraceTable:
    """the attribute layouts omci_trace prints with (src/trace/trace_dec.c: the a<N>[] arrays and trc_attr_table's
    switch), PARSED from that file at run time, so our reply's bytes are rendered with exactly the recording's rules
    (attr_value_text: TRC_U %u, TRC_P 0x%04x, TRC_S quoted text without trailing NULs, \\xNN escapes; TRC_VF the 12
    vid/prio slots; TRC_XV hex + decoded row; TRC_H hex) and the walk's mask order and stop rules. Read-only."""
    ENT = re.compile(r'\{\s*(\d+)\s*,\s*(TRC_\w+)\s*,\s*"([^"]*)"\s*\}')

    def __init__(self, path):
        src = open(path, encoding="utf-8").read()
        arrays = {}
        for m in re.finditer(r"static const struct trc_attr (a\d+)\[\]\s*=\s*\{(.*?)\};", src, re.S):
            arrays[m.group(1)] = [(int(a), t, n) for a, t, n in self.ENT.findall(m.group(2))]
        fn = src[src.index("const struct trc_attr *trc_attr_table("):]
        fn = fn[:fn.index("\n}\n")]
        self.tab = {int(c): arrays[a] for c, a in re.findall(r"T\((\d+),\s*(a\d+)\)", fn)}
        if not self.tab or any(not v for v in self.tab.values()):
            raise ValueError("no attribute table parsed from %s" % path)

    @staticmethod
    def text(p):
        p = p.rstrip(b"\0")
        return "".join(chr(b) if 0x20 <= b < 0x7f and b != 0x5c else "\\x%02x" % b for b in p)

    def value(self, typ, p):
        if typ == "TRC_U":
            return str(int.from_bytes(p, "big"))
        if typ == "TRC_P":
            return "0x%04x" % int.from_bytes(p, "big")
        if typ == "TRC_S":
            return '"%s"' % self.text(p)
        if typ == "TRC_VF":
            return " ".join("%u/%u" % (t & 0xfff, t >> 13) for t in struct.unpack(">%dH" % (len(p) // 2), p)) + \
                " (vid/prio of the 12 slots)"
        return p.hex()                  # TRC_H; TRC_XV's line starts with this hex (the decoded row follows " = ")

    def render(self, cls, mask, msg, v0, v1):
        """{attr index: (name, value text or None, stop reason or None, type)} as walk() + cb_text produce them"""
        out, off = {}, v0
        tab = self.tab.get(cls)
        if not tab or not mask:
            return out
        for a in range(16):
            if not mask & (0x8000 >> a):
                continue
            if a >= len(tab):
                out[a + 1] = (None, None, "attribute layout not known to this decoder", None)
                break
            size, typ, name = tab[a]
            if off + size > v1:
                out[a + 1] = (name, None, "not in this message (the values end before it)" if off >= v1
                              else "value cut at the end of the value bytes", typ)
                break
            out[a + 1] = (name, self.value(typ, msg[off:off + size]), None, typ)
            off += size
        return out


# ------------------------------------------------------------------ the recording (omci_trace text) -------------
HDR = re.compile(r"^#(\d+) t=(\d+)s (down|up) (?:OLT>ONU|ONU>OLT) tci=0x([0-9a-f]+) (.*)$")


BEFORE = re.compile(r"^      \[before: ([0-9a-f]+)\]( \[secret\])?$")


def parse_recording(path):
    """the records of an omci_trace text dump (as pon_watch/tester_report wrote it): a list of dicts with seq, dir, tci,
    the text after the tci, and the indented attribute lines that follow it; TASKS #632 N2.6 — a record a rule changed, from
    omcid's own log, also has "before": the message as omcid made it (its "      [before: <hex>]" line), else None"""
    recs = []
    for line in open(path, encoding="utf-8", errors="replace"):
        line = line.rstrip("\n")
        m = HDR.match(line)
        if m:
            recs.append({"seq": int(m.group(1)), "t": int(m.group(2)), "dir": m.group(3), "tci": int(m.group(4), 16),
                         "text": m.group(5), "attrs": [], "before": None})
            continue
        b = BEFORE.match(line)
        if recs and b:
            recs[-1]["before"] = bytes.fromhex(b.group(1))
        elif recs and line.startswith("      ") and line.strip():
            recs[-1]["attrs"].append(line.strip())
    return recs


REQ = re.compile(r"^(?P<act>[A-Za-z ]+?) request class (?P<cls>\d+) \([^)]*\) inst 0x(?P<inst>[0-9a-f]+)(?: mask 0x(?P<mask>[0-9a-f]+))?")
RSP = re.compile(r"^(?P<act>[A-Za-z ]+?) response class (?P<cls>\d+)(?: \((?:[^()]|\([^()]*\))*\))? inst 0x(?P<inst>[0-9a-f]+)"
                 r"(?P<rest>.*)$")      # the class name is optional (class 247) and may nest "(... (vendor-specific))"


def frames_from_recording(recs, max_frames):
    """the downstream requests this phase can rebuild from the text: Get (mask), MIB reset, MIB upload, MIB upload next
    (the command sequence number counted from the last MIB upload: G.988 A.2.x - the text does not print it, INFERENCE),
    Get all alarms (retrieval mode 0 assumed: not printed), Get all alarms next (counted). Stops at the first request it
    cannot rebuild (Create/Set/... need the attribute encoder - phase 2), so the fed prefix is a real session's prefix."""
    out, skipped, up_seq, aa_seq = [], None, 0, 0
    for r in recs:
        if r["dir"] != "down":
            continue
        m = REQ.match(r["text"])
        if not m:
            skipped = "seq %d unparsed: %s" % (r["seq"], r["text"][:80])
            break
        act, cls, inst = m.group("act"), int(m.group("cls")), int(m.group("inst"), 16)
        if act == "Get":
            content = struct.pack(">H", int(m.group("mask") or "0", 16))
        elif act in ("MIB reset", "MIB upload"):
            content = b""
            up_seq = 0
        elif act == "MIB upload next":
            content = struct.pack(">H", up_seq)
            up_seq += 1
        elif act == "Get all alarms":
            content = b"\x00"
            aa_seq = 0
        elif act == "Get all alarms next":
            content = struct.pack(">H", aa_seq)
            aa_seq += 1
        else:
            skipped = "seq %d: %s request (needs the phase-2 attribute encoder)" % (r["seq"], act)
            break
        out.append({"rec_seq": r["seq"], "tci": r["tci"], "act": ACT[act], "cls": cls, "inst": inst,
                    "frame": baseline(r["tci"], ACT[act], cls, inst, content)})
        if len(out) >= max_frames:
            break
    return out, skipped


def frames_from_encoder(a, recs, work):
    """PHASE 3: every downstream request of the recording, encoded by omci_encode.py (text -> frame; the bytes the text does
    not hold from the tester's MIB snapshot, the standard, or a recorded substitution - each frame carries its sources and
    VERDICT), proved by the real decoder's round trip. --feed prefix keeps phase 1's feed (and proves the encoder gives it
    byte for byte)."""
    sys.path.insert(0, HERE)
    import omci_encode as oe
    os.makedirs(os.path.join(work, "build"), exist_ok=True)
    try:
        helper = oe.Helper(None, os.path.join(work, "build"), cc=a.host_cc)
    except RuntimeError as e:
        broken("the encoder's host helper did not build: %s" % e)
    snap = None if a.no_snapshot else (a.snapshot or oe.find_mib(a.recording))
    enc = oe.Encoder(oe.Model(a.model), helper, a.recording, snap, rendered_dir=work)
    if enc.raw:
        # RAW: the text side is the real decoder's rendering of the recorded bytes; every recorded reply also keeps its
        # bytes, so the comparison adds a byte-for-byte row (compare())
        recs[:] = sorted(parse_recording(enc.rendered), key=lambda r: r["seq"])
        for r in recs:
            b = enc.bytes.get(r["seq"])
            if b and r["dir"] == "up" and r["seq"] in enc.raw_seqs:
                r["raw"] = bytes(b["msg"][:b["len"]])
        print("encoder: %d RAW record(s) - their downstream frames are fed verbatim; the text rendered by the real "
              "decoder: %s" % (len(enc.raw_seqs), enc.rendered))
    if not recs:
        broken("no records parsed from %s" % a.recording)
    ef = enc.trust(enc.encode_all())
    if a.selftest_rc2 == "bad-encoder":       # rc-2 SELF-TEST: a frame that contradicts the text must stop the run
        f0 = next(f for f in ef if f["frame"] is not None)
        fb = bytearray(f0["frame"])
        fb[6] ^= 0x01                          # a bit of the ME instance: always text-fixed
        f0["frame"] = bytes(fb)
    proof = enc.prove(ef)
    summ = oe.summarise(ef)
    print("encoder: %d downstream records; MIB snapshot %s (%s)" % (len(ef), snap or "none",
          "; ".join("%s: before #%d, after #%d" % (sn["source"][:40], sn["lo"], sn["hi"]) for sn in enc.snaps) or "-"))
    print("   verdicts %s" % json.dumps(summ["verdicts"], sort_keys=True))
    for k, v in sorted(summ["refusal_kinds"].items(), key=lambda kv: -kv[1]):
        print("   refused/zero-filled x%-4d %s" % (v, k))
    print("   PROOF: decoder(encoder(line)) == line for %d of %d (%d header-only); every text-fixed bit equal for %d; "
          "snapshot vs printed value %d compared, %d differ %s" % (proof["text_equal"], proof["frames"], proof["headers_only"],
          proof["bits_equal"], proof["snapshot_fidelity"]["compared"], proof["snapshot_fidelity"]["differ"],
          proof["snapshot_fidelity"]["differ_rows"][:4]))
    if proof["text_equal"] != proof["frames"] or proof["bits_equal"] != proof["frames"]:
        for x in proof["bad_text"][:3] + proof["bad_bits"][:3]:
            print("   PROOF FAIL %s" % x)
        broken("the encoder's round trip failed: a fed frame would contradict the recording")
    check("encoder: decoder(encoder(line)) == line and every text-fixed bit equal, for all %d encoded requests"
          % proof["frames"], True)
    # where the feed starts: a ring that wrapped (its first record is not #1) begins mid-session, which a daemon fresh from
    # its template cannot answer like the unit did - so --start auto begins at the first MIB reset after a wrap
    first = min(r["seq"] for r in recs)
    resets = [f["rec_seq"] for f in ef if f.get("act") == 15]
    start = first
    if a.start == "reset" and not resets:
        broken("--start reset: the recording holds no MIB reset")
    if a.start == "reset" or (a.start == "auto" and first > 1 and resets):
        start = resets[0]
    elif a.start == "auto" and first > 1:
        print("   NOTE: the ring wrapped (the recording begins at #%d) and holds no MIB reset: fed from its first record, "
              "mid-session" % first)
        CTX["midsession"] = True
    CTX["created"] = {(f["cls"], f["inst"]) for f in ef if f.get("act") == 4}
    ef = [f for f in ef if f["rec_seq"] >= start]
    if start != first:
        print("   feed starts at the first MIB reset, #%d (the recording begins at #%d: the ring wrapped)" % (start, first))
    old, _ = frames_from_recording([r for r in recs if r["seq"] >= start], 10 ** 9)
    PREFIX = {9, 15, 13, 14, 11, 12}
    pre = []
    for f in ef:
        if f["frame"] is None or f["act"] not in PREFIX:
            break
        pre.append(f)
    # phase 1's builder stops at the first line its regex cannot read (a class without a name, a nested one), so its
    # output must be a PREFIX of the encoder's, byte for byte
    same = len(pre) >= len(old) > 0 and all(x["frame"] == y["frame"] for x, y in zip(pre, old))
    if enc.raw and not old:
        print("   (phase 1's builder reads text only: no check against it for a raw recording)")
    elif not old and ef and ef[0]["act"] not in PREFIX:
        # W871 (sudo's B trace: it opens with the OLT's Sets, #437): phase 1's builder stops AT the first request, so 0 frames is
        # its right answer and there is nothing to compare — not a pass (it compared nothing), not a FAIL (until W871 this
        # check failed every such recording: `len(old) > 0` keeps it from passing vacuously). A recording that OPENS with a
        # request the builder reads and still yields 0 frames still FAILs below.
        print("   (phase 1's builder stops at the feed's first request, a %s of class %d: no prefix to compare it with)"
              % (next((k for k, v in ACT.items() if v == ef[0]["act"]), "action %d" % ef[0]["act"]), ef[0]["cls"]))
    else:
        check("encoder: phase 1's own builder's frames (%d) are byte-identical to the encoder's first %d" % (len(old), len(old)),
              same, "first difference at k%d" % next((i for i, (x, y) in enumerate(zip(pre, old)) if x["frame"] != y["frame"]),
                                                       min(len(pre), len(old))))
    chosen = pre if a.feed == "prefix" else [f for f in ef if f["frame"] is not None]
    frames = []
    for f in (chosen[:a.max_frames] if a.max_frames else chosen):
        frames.append({k: f[k] for k in ("rec_seq", "tci", "act", "cls", "inst", "frame", "verdict", "trust", "parts", "subst",
                                         "lib_hook_me") if k in f})
    refused = [f for f in ef if f["frame"] is None]
    skipped = None
    if a.feed == "prefix" and len(pre) < len(ef):
        skipped = "seq %d: %s request (--feed prefix)" % (ef[len(pre)]["rec_seq"], ef[len(pre)].get("act_name"))
    elif refused:
        skipped = "%d refused, not fed: %s" % (len(refused), "; ".join("#%d %s" % (f["rec_seq"], f["refusal"]) for f in refused[:6]))
    if a.readback and a.feed == "all":
        rb = enc.readback(ef)
        print("   readback: %d Get frames (every SNAP-sourced value no later write touches, %d values; %d of them placed "
              "just before the MIB reset that wipes them, the rest after the feed)"
              % (len(rb), sum(len(x["readback"]) for x in rb), sum(1 for x in rb if x["before_seq"] is not None)))
        before = {}
        for x in rb:
            before.setdefault(x["before_seq"], []).append(x)
        merged = []
        for f in frames:
            merged += before.pop(f["rec_seq"], [])
            merged.append(f)
        for v in before.values():          # after the feed (None), or a reset that is not fed
            merged += v
        frames = merged
    if a.mibcompare and a.feed == "all":
        mc = enc.mibcompare()
        print("   mibcompare: %d Get frames after the feed - every readable non-table attribute of the %d MEs the last "
              "snapshot holds (%d values)" % (len(mc), len({(x["cls"], x["inst"]) for x in mc}),
                                             sum(len(x["mibcompare"]) for x in mc)))
        frames += mc
    if a.then_reset:
        frames += then_reset_frames(frames)
        print("   then-reset: a MIB reset (ME 2) and a Get of ONU data after the feed - the reset's driver calls and the "
              "driver state it leaves are compared between the daemons")
    meta = {"snapshot": snap, "snapshots": [{k: v for k, v in sn.items() if k != "values"} for sn in enc.snaps],
            "summary": summ, "proof": proof, "refused": [{"rec_seq": f["rec_seq"], "why": f["refusal"]} for f in refused]}
    return frames, skipped, meta


def then_reset_frames(frames):
    """--then-reset: a MIB reset of ONU data (2, 0) and, after it, a Get of its MIB data sync (attr 1) - the Get's pop is
    where the driver model dumps the state the reset left (st_dump). TCIs no fed frame uses (a repeated TCI is a
    retransmission to the daemon)."""
    used = {f["tci"] for f in frames}
    free = [t for t in range(0x7ef0, 0x8000) if t not in used][:2]
    return [{"tci": free[0], "label": "then-reset", "act": 15, "cls": 2, "inst": 0,
             "frame": baseline(free[0], 15, 2, 0)},
            {"tci": free[1], "label": "after-reset", "act": 9, "cls": 2, "inst": 0,
             "frame": baseline(free[1], 9, 2, 0, struct.pack(">H", 0x8000))}]


def recorded_reply(recs, req_seq, tci):
    """the first upstream record after req_seq with the same TCI (the recorded answer)"""
    for r in recs:
        if r["seq"] > req_seq and r["dir"] == "up" and r["tci"] == tci:
            return r
    return None


def hand_frames():
    """--hand: built to G.988 baseline by hand (no recording): Get ONU2-G OMCC version, Get ONU-G vendor id + version,
    Get ONU data MIB data sync, MIB reset, MIB upload, 3x MIB upload next"""
    f = [(0x1001, 9, 257, 0, struct.pack(">H", 0x4000)), (0x1002, 9, 256, 0, struct.pack(">H", 0xc000)),
         (0x1003, 9, 2, 0, struct.pack(">H", 0x8000)), (0x1004, 15, 2, 0, b""), (0x1005, 13, 2, 0, b""),
         (0x1006, 14, 2, 0, struct.pack(">H", 0)), (0x1007, 14, 2, 0, struct.pack(">H", 1)), (0x1008, 14, 2, 0, struct.pack(">H", 2))]
    return [{"rec_seq": None, "tci": t, "act": a, "cls": c, "inst": i, "frame": baseline(t, a, c, i, x)} for t, a, c, i, x in f]


def hand_file_frames(path):
    """--hand-file: frames written by hand, one per line `TCI ACTION CLASS INSTANCE [CONTENT-HEX]` (numbers in Python int
    syntax: 0x.. or decimal; the content zero-padded to 32 B, a baseline frame with its MIC); '#' starts a comment. For a
    feed no recording holds (a class no tester session creates, e.g. ME 65282 / ME 53 — #375 2026-10-15). An ACTION ending
    in `-` (e.g. `20-`) is sent with AR CLEAR and expects no reply (TASKS #622: a Download Section inside a window). A line
    `pause SECONDS` (W878 + W879: one mechanism) makes the feed wait that long, in real time, after the frame before it is done
    (its reply and its quiet wait) and before the next is released — both daemons run on the host's clock under qemu and get the
    same pauses, so this is how a feed reaches a timeout (the table copies' 60 s, W878) or plays an OLT whose set-up goes on past
    the old VLAN recipe's MIB-quiet time (TASKS #653, W879); what the daemons send or call meanwhile lands in that frame's lists.
    A pause before the first frame is refused. (The `expect-recipe` / `expect-differ` / `expect-write` lines that judged OUR
    omcid's VLAN recipe went with the recipe executor, TASKS #672; W1011.)"""
    out = []
    for ln, line in enumerate(open(path), 1):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        f = line.split()
        if f[0] == "pause":
            try:
                secs = float(f[1]) if len(f) == 2 else -1.0
            except ValueError:
                secs = -1.0
            if not out or not (0.0 < secs <= 600.0):
                broken("--hand-file %s:%d: want `pause SECONDS` (0 < s <= 600) after a frame, got %r" % (path, ln, line))
            out[-1]["pause_after"] = out[-1].get("pause_after", 0.0) + secs
            continue
        if len(f) not in (4, 5):
            broken("--hand-file %s:%d: want TCI ACTION CLASS INSTANCE [HEX], got %r" % (path, ln, line))
        ar = not f[1].endswith("-")
        if not ar:
            f[1] = f[1][:-1]
        try:
            t, act, cls, inst = (int(x, 0) for x in f[:4])
            content = bytes.fromhex(f[4]) if len(f) == 5 else b""
        except ValueError as e:
            broken("--hand-file %s:%d: %s" % (path, ln, e))
        if len(content) > 32 or not (0 <= act < 32):
            broken("--hand-file %s:%d: content over 32 B or action out of range" % (path, ln))
        out.append({"rec_seq": None, "tci": t, "act": act, "cls": cls, "inst": inst, "expect_reply": ar,
                    "frame": baseline(t, act, cls, inst, content, ar=ar)})
    if not out:
        broken("--hand-file %s: no frame" % path)
    return out


# ------------------------------------------------------------------ decoding a reply ----------------------------
def decode(msg):
    """the fields of a baseline upstream message (44 bytes: omcid hands the driver no MIC) as a dict"""
    if len(msg) < 40:
        return {"short": len(msg)}
    tci, mt, dev, cls, inst = struct.unpack(">HBBHH", msg[:8])
    c = msg[8:40]
    d = {"tci": tci, "mt": mt, "ak": bool(mt & 0x20), "action": mt & 0x1f, "dev": dev, "cls": cls, "inst": inst, "_msg": msg}
    a = mt & 0x1f
    if a in (15, 4, 6, 8, 24, 18, 25, 29):           # MIB reset, Create, Delete, Set, Synchronize time, Test, Reboot, Set table
        d["result"] = c[0]
    elif a == 26:                                      # Get next: result, then the table's bytes
        d["result"] = c[0]
        d["values"] = c[1:32]
    elif a in (9, 28):
        d["result"], d["mask"] = c[0], struct.unpack(">H", c[1:3])[0]
        d["values"] = c[3:28]
        d["opt_mask"], d["exec_mask"] = struct.unpack(">HH", c[28:32])
    elif a == 13:
        d["count"] = struct.unpack(">H", c[0:2])[0]
    elif a == 14:
        d["up_cls"], d["up_inst"], d["up_mask"] = struct.unpack(">HHH", c[0:6])
        d["values"] = c[6:32]
    elif a == 11:
        d["count"] = struct.unpack(">H", c[0:2])[0]
    return d


# attribute values that depend on WHEN the reply is made, not on the request (compared for presence only):
#  ONU2-G (257) attr 10 SysUpTime = the unit's uptime in 10 ms ticks (G.988 9.1.2); under qemu it is the host's.
VOLATILE = {(257, 10): "SysUpTime"}

ATTR_LINE = re.compile(r"^attr (\d+)(?: (.+?))? = (.*)$")
ATTR_STOP = re.compile(r"^attr (\d+)(?: (.+?))?: (.*)$")


def compare(req, d, rec):
    """the reply vs the recorded reply, on what the recording's text fixes: a list of (field, ours, recorded, verdict)"""
    rows = []
    t = rec["text"]
    m = RSP.match(t)
    if not m:
        return [("text", None, t[:60], "unparsed")]

    def row(f, o, r):
        rows.append((f, o, r, "=" if o == r else "DIFF"))
    row("action", ACT_NAME.get(d.get("action")), m.group("act"))
    row("class", d.get("cls"), int(m.group("cls")))
    row("inst", d.get("inst"), int(m.group("inst"), 16))
    rest = m.group("rest")
    mr = re.search(r"result (\d+)", rest)
    if mr:
        row("result", d.get("result"), int(mr.group(1)))
    mm = re.search(r"result \d+ \([^)]*\) mask 0x([0-9a-f]+)", rest)
    if mm and "mask" in d:
        row("mask", d["mask"], int(mm.group(1), 16))
    mc = re.search(r"upload commands (\d+)", rest)
    if mc:
        row("upload_count", d.get("count"), int(mc.group(1)))
    mu = re.search(r"uploads ME (\d+) \([^)]*\) inst 0x([0-9a-f]+) mask 0x([0-9a-f]+)", rest)
    if mu:
        row("up_cls", d.get("up_cls"), int(mu.group(1)))
        row("up_inst", d.get("up_inst"), int(mu.group(2), 16))
        row("up_mask", d.get("up_mask"), int(mu.group(3), 16))
    if "[changed by a rule" in t:
        if rec.get("before") is not None:
            # TASKS #632 N2.6: the LOG-BACKED class — omcid's log keeps the message as omcid made it, before the rule: OUR
            # reply is compared with THAT, byte for byte outside the volatile attributes (the attribute rows below keep
            # comparing the as-sent values, which the rule changed)
            mine = d.get("_msg", b"")[:len(rec["before"])]
            rows.append(("before-image", mine.hex(), rec["before"].hex(),
                         "=" if reply_equal(mine.hex(), rec["before"].hex()) else "DIFF"))
        else:
            rows.append(("rule", None, "recorded reply was rewritten by a lib_hook rule", "NOTE"))
    # the attribute values, rendered from OUR bytes by the recording's own rules (TraceTable) and compared as text
    msg = d.get("_msg", b"")
    if TT and d.get("action") == 9 and d.get("ak") and "mask" in d:
        ours = TT.render(d["cls"], d["mask"], msg, 11, 36)
    elif TT and d.get("action") == 14 and d.get("ak") and "up_cls" in d:
        ours = TT.render(d["up_cls"], d["up_mask"], msg, 14, 40)
    else:
        ours = {}
    seen = set()
    for a in rec["attrs"]:
        a = re.sub(r" \[secret\]$", "", a)
        ma = ATTR_LINE.match(a)
        ms = None if ma else ATTR_STOP.match(a)
        if not (ma or ms):
            continue
        n = int((ma or ms).group(1))
        seen.add(n)
        o = ours.get(n)
        if ms:
            rows.append(("attr%d stop" % n, o[2] if o else None, ms.group(3)[:60], "=" if o and o[2] == ms.group(3) else "DIFF"))
            continue
        rv = ma.group(3)
        if rv.startswith("[masked") or rv.startswith("[blanked") or rv == "[masked]":
            rows.append(("attr%d %s" % (n, ma.group(2)), o[1][:40] if o and o[1] else None, rv[:40], "masked"))
            continue
        if not o or o[1] is None:
            rows.append(("attr%d %s" % (n, ma.group(2)), None, rv[:60], "DIFF"))
            continue
        ov = o[1]
        if o[3] == "TRC_XV":
            rv = rv.split(" = ")[0]
        ucls = d["up_cls"] if d.get("action") == 14 else d.get("cls")
        if (ucls, n) in VOLATILE:
            rows.append(("attr%d %s" % (n, ma.group(2)), ov[:60], rv[:60], "volatile"))
            continue
        rows.append(("attr%d %s" % (n, ma.group(2)), ov[:60], rv[:60], "=" if ov == rv else "DIFF"))
    for n, o in ours.items():              # an attribute we print that the recording does not (or vice versa above)
        if n not in seen:
            rows.append(("attr%d %s" % (n, o[0]), (o[1] or o[2] or "")[:60], None, "DIFF"))
    if rec.get("raw") is not None:         # a RAW recording: the whole reply, byte for byte outside volatile attributes
        rows.append(("bytes", msg.hex(), rec["raw"].hex(),
                     "=" if reply_equal(msg.hex(), rec["raw"].hex()) else "DIFF"))
    return rows


# ------------------------------------------------------------------ build + chroot -------------------------------
class Build:
    def __init__(self, cc, out):
        self.out = out
        os.makedirs(out, exist_ok=True)
        staging = os.environ.get("STAGING_DIR") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(cc))))
        env = dict(os.environ, STAGING_DIR=staging)
        # OUR dynamic omcid's loader + libraries come from here (omcid_runtime.install): the toolchain the cross gcc lives in
        # and its sibling target staging dir (the headers / libraries it was linked against)
        self.toolchain = os.path.dirname(os.path.dirname(os.path.abspath(cc)))
        self.staging = os.environ.get("TARGET_STAGING") or os.path.join(os.path.dirname(self.toolchain), "target-mips_24kc_musl")
        gccinc = run_ck([cc, "-print-file-name=include"], env=env).strip()
        stub_c = os.path.join(out, "stub.c")
        open(stub_c, "w").write("int omcid_exec_diff_stub;\n")
        gcc_stub = os.path.join(out, "libgcc_s.so.1")    # the shim NEEDs libgcc_s.so.1, so the real one stays loaded
        run_ck([cc, "-fPIC", "-shared", "-nostdlib", "-Wl,-soname,libgcc_s.so.1", "-o", gcc_stub, stub_c], env=env)
        cli_stub = os.path.join(out, "libcli_link.so.1")  # link-time stand-in: the NEEDED string is all that matters
        run_ck([cc, "-fPIC", "-shared", "-nostdlib", "-Wl,-soname,libcli.so.1", "-o", cli_stub, stub_c], env=env)
        self.shim = os.path.join(out, "libvxdf0.so.1")
        run_ck([cc, "-O2", "-fPIC", "-shared", "-nostdlib", "-fno-stack-protector", "-ffreestanding", "-mno-mips16",
                "-nostdinc", "-isystem", gccinc, "-G0", "-mips32r2", "-EB", "-Wall", "-Werror", "-Wl,-soname,libvxdf0.so.1",
                "-o", self.shim, os.path.join(HERE, "omcidev.c"), "-Wl,--no-as-needed", gcc_stub], env=env)
        self.hook = os.path.join(out, "lib_hook.so")
        run_ck([cc, "-fPIC", "-shared", "-nostdlib", "-Wl,-soname,lib_hook.so", "-o", self.hook, stub_c,
                "-Wl,--no-as-needed", cli_stub], env=env)
        self.sh = os.path.join(out, "sh")
        run_ck([cc, "-static", "-O2", "-mips32r2", "-EB", "-Wall", "-o", self.sh, os.path.join(HERE, "omsh.c")], env=env)
        # the SAME stub as a HOST-static program, for /usr/sbin/fw_printenv and fw_setenv (OUR omcid's env reads): our
        # proc_spawn hands its child a fixed environment (PATH only, lib/proc/proc.c), so a MIPS child started under the
        # HOST's binfmt qemu-mips ran WITHOUT QEMU_CPU=34Kf and died with SIGILL (DATA: run by hand 2026-10-14; INFERENCE: a
        # DSP-ASE instruction of the toolchain's musl, which the default qemu CPU lacks) — the image box's own binfmt entry
        # pins 34Kf since W929, so that is no longer why; the stub stays HOST-static because a host binary needs no emulator:
        # it is plumbing of the fake environment, not of either daemon.
        self.sh_host = os.path.join(out, "omsh_host")
        r = subprocess.run(["gcc", "-static", "-O2", "-o", self.sh_host, os.path.join(HERE, "omsh.c")],
                           capture_output=True, text=True)
        if r.returncode:        # no host static libc: OUR env writes fail in the chroot (a probe limit, said aloud)
            print("omcid_exec_diff: WARNING host-static omsh build failed (%s): OUR omcid's fw_setenv writes (and a "
                  "pre-F16 build's fw_printenv reads) will fail" % (r.stderr or r.stdout).strip()[:200])
            self.sh_host = self.sh


def inject_shim(path):
    d = bytearray(open(path, "rb").read())
    i = d.find(SHIM_NEEDED)
    if i < 0 or d.find(SHIM_NEEDED, i + 1) >= 0:
        broken("NEEDED string libgcc_s.so.1 not unique in %s" % path)
    d[i:i + len(SHIM_NEEDED)] = SHIM_INJECT
    open(path, "wb").write(d)


class Root:
    def __init__(self, a, build, R, mib, fixtures=None, ours=None, sabotage=None):
        self.R = R
        self.ours = ours
        self.library_from = None        # OUR side: (the omci-utils-ng tree whose persona library is installed, why)
        self.library_recipe = None      # OUR side: the image recipe the library was installed by (install_library)
        if os.path.exists(R):
            shutil.rmtree(R)
        for d in ("lib", "usr/lib", "dev", "tmp/log", "var/run", "bin", "fix/ior", "fix/force", "fix/cli", "fix/feed", "out",
                  "etc/config", "etc/mibs", "opt/lantiq/bin", "proc/driver/onu"):
            os.makedirs(self.p(d), exist_ok=True)
        s2 = os.path.realpath(a.stock2)
        for d, names in LIBS.items():
            for n in names:
                src = os.path.realpath(os.path.join(s2, d, n))
                if not src.startswith(s2 + "/") or not os.path.isfile(src):
                    broken("stock2 library %s/%s not found under %s" % (d, n, a.stock2))
                shutil.copyfile(src, self.p(d + "/" + n))
        os.makedirs(self.p("sbin"), exist_ok=True)
        src = os.path.join(s2, "sbin/ubusd")      # omcid's ubus_connect must succeed (README OBSTACLES O3)
        if not os.path.isfile(src):
            broken("stock2 sbin/ubusd missing")
        shutil.copyfile(src, self.p("sbin/ubusd"))
        os.chmod(self.p("sbin/ubusd"), 0o755)
        # TASKS #632 N1.0 (DESIGN_N1_UBUS_API R6): `a.image_ubus` = an OpenWrt rootfs (build_dir/.../root-lantiq) whose ubusd
        # and `ubus` CLI replace stock2's — the API harness (api_xdiff.py) measures OUR omcid against the image's own ubus,
        # never stock2's 2014-era one; their musl loader + libraries go where OUR omcid's do (/usr/lib/omcid-musl). Default
        # off: every other run is unchanged.
        self.image_ubus = getattr(a, "image_ubus", "") or ""
        if self.image_ubus:
            # W914: the image's `ubus` CLI connects to its compiled-in /var/run/ubus/ubus.sock; the ubusd here listens at
            # /var/run/ubus.sock (both libubus paths omcid's glue tries) — a link, so OUR omci_pipe / omci_simulate reach it
            os.makedirs(self.p("var/run/ubus"), exist_ok=True)
            os.symlink("/var/run/ubus.sock", self.p("var/run/ubus/ubus.sock"))
            for rel in ("sbin/ubusd", "bin/ubus"):
                isrc = os.path.join(self.image_ubus, rel)
                if not os.path.isfile(isrc):
                    broken("image %s missing under %s" % (rel, self.image_ubus))
                shutil.copyfile(isrc, self.p(rel))
                os.chmod(self.p(rel), 0o755)
                try:
                    omcid_runtime.install(self.R, isrc, build.toolchain, build.staging, libdir="/usr/lib/omcid-musl")
                except (FileNotFoundError, omcid_runtime.NotElf) as e:
                    broken("the image's %s runtime: %s" % (rel, e))
        for rel in ("opt/lantiq/bin/omci_usock_server",):   # README OBSTACLES O8
            src = os.path.join(s2, rel)
            if not os.path.isfile(src):
                broken("stock2 %s missing" % rel)
            shutil.copyfile(src, self.p(rel))
            os.chmod(self.p(rel), 0o755)
        shutil.copyfile(build.shim, self.p("lib/libvxdf0.so.1"))
        shutil.copyfile(build.hook, self.p("usr/lib/lib_hook.so"))
        shutil.copyfile(build.sh, self.p("bin/sh"))
        os.chmod(self.p("bin/sh"), 0o755)
        # OUR omcid runs fw_setenv by argv (no shell; proc_spawn's path /usr/sbin first) — and, before W906 F16 (an older
        # --ours build), fw_printenv: the same stub (host-static, see Build) under those names answers the same /fix/sh.map
        # lines (omsh.c). Not on stock2's PATH (/bin:/usr/bin:/opt/lantiq/bin), whose popen goes through /bin/sh as before.
        os.makedirs(self.p("usr/sbin"), exist_ok=True)
        for n in ("fw_printenv", "fw_setenv"):
            shutil.copyfile(build.sh_host, self.p("usr/sbin/" + n))
            os.chmod(self.p("usr/sbin/" + n), 0o755)
        for n in ("onu0", "optic0"):
            open(self.p("dev/" + n), "w").close()
        # OUR omcid's proc_spawn opens /dev/null for a child's unused stdio (fw_setenv); without it every child exits 127
        # before its exec (DATA: qemu strace, 2026-10-14 - open("/dev/null") ENOENT in the clone child) and the env writes
        # fail. No device node can be made here (a userns mount is nodev), so an empty REGULAR file:
        # reads are EOF, writes land in it. stock2's popen does not open it.
        open(self.p("dev/null"), "w").close()
        # ubusd exits 1 without /dev/urandom (README OBSTACLES O4); no device node can be made in the user namespace, so a
        # REGULAR file of fixed pseudo-random bytes stands in - deterministic ids, run to run
        with open(self.p("dev/urandom"), "wb") as f:
            x = 0x2545F491
            buf = bytearray()
            for _ in range(1 << 18):
                x = (x * 1103515245 + 12345) & 0xffffffff
                buf += struct.pack(">I", x)
            f.write(bytes(buf))
        open(self.p("fix/mode"), "w").write("fixed")
        if getattr(a, "in_cap", 0):
            open(self.p("fix/in_cap"), "w").write("%d" % a.in_cap)
        fx = IOR_FIXTURES if fixtures is None else fixtures
        for key, b in fx.items():
            if key == "_sh":                   # not a typed-read fixture: the --mutant env override below
                continue
            name = ("%x.%x" % key) if isinstance(key, tuple) else ("%x" % key)
            open(self.p("fix/ior/%s.bin" % name), "wb").write(b)
        open(self.p("proc/mtd"), "w").write(PROC_MTD)
        # W986: ME 135's counter files (stock2's reader @0x419240 and ours read them; hand_iphost_pm.txt): the r660 tester's
        # /proc/net/snmp and stock2's 3.10.108 TcpExt header with numbered values (src/omcid/test/fixtures/proc_net/, whose
        # omcid_test_pm.c t_pm_iphost_proc says where each came from) — column 60, stock2's, is TCPAbortOnMemory, ours by name
        os.makedirs(self.p("proc/net"), exist_ok=True)
        for dst, src in (("snmp", "r660_snmp"), ("netstat", "k310_netstat")):
            shutil.copyfile(os.path.join(PROC_NET_FIX, src), self.p("proc/net/" + dst))
        # TASKS #622: mod_onu's download window /proc/driver/onu/gpe_omci_dl_data — a REGULAR file the driver model rewrites
        # (omcidev_core.h dl_publish), empty until a window closes, as the real file is
        os.makedirs(self.p("proc/driver/onu"), exist_ok=True)
        open(self.p("proc/driver/onu/gpe_omci_dl_data"), "wb").close()
        with open(self.p("fix/sh.map"), "w") as f:
            for k, v in dict(SH_MAP, **fx.get("_sh", {})).items():
                f.write("%s\t0\t%s\n" % (k, v.replace("\n", "\\n")))
        # W906 F16: the same variables for OUR omcid's in-process read (the unit's /etc/fw_env.config shape: two copies; the
        # lock file /var/lock/fw_printenv.lock is made by omng_env.c as the boot scripts make it)
        envv = env_of_sh(dict(SH_MAP, **fx.get("_sh", {})))
        for i, flag in ((0, 1), (1, 0)):
            open(self.p("fix/uenv%d.bin" % i), "wb").write(env_image(envv, flag))
        open(self.p("etc/fw_env.config"), "w").write("/fix/uenv0.bin 0x0 0x%x 0x%x\n/fix/uenv1.bin 0x0 0x%x 0x%x\n"
                                                     % (UENV_SIZE, UENV_SIZE, UENV_SIZE, UENV_SIZE))
        for n in ("passwd", "group"):           # ubusd's ACL resolves the peer uid by name: no passwd = client closed (O5)
            src = os.path.join(s2, "etc", n)
            if not os.path.isfile(src):
                broken("stock2 etc/%s missing" % n)
            shutil.copyfile(src, self.p("etc/" + n))
        for n in ("gpon", "omci", "network"):   # network: ME 134 (IP host) reads and reverts it through uci
            src = os.path.join(s2, "etc/config", n)
            if not os.path.isfile(src):
                broken("stock2 config %s missing" % src)
            shutil.copyfile(src, self.p("etc/config/" + n))
        # --mib-file: a template FILE (a tester's omcid.sh-patched copy, e.g. pon_slot / veip_layout) installed as
        # /etc/mibs/<its basename> (= a.mib, set in main); else the stock2 template of that name
        mf = getattr(a, "mib_file", "")
        src = mf if mf else os.path.join(s2, "etc/mibs", mib)
        if not os.path.isfile(src):
            broken("MIB template %s missing" % src)
        shutil.copyfile(src, self.p("etc/mibs/" + mib))
        src = os.path.join(s2, OMCID)
        if not os.path.isfile(src):
            broken("stock2 omcid missing: %s" % src)
        self.omcid_md5 = __import__("hashlib").md5(open(src, "rb").read()).hexdigest()
        shutil.copyfile(src, self.p(OMCID))
        inject_shim(self.p(OMCID))
        os.chmod(self.p(OMCID), 0o755)
        if ours:                                 # OUR omcid: instrumented (omcidev_wrap.c), at its own path
            os.makedirs(self.p("usr/sbin"), exist_ok=True)
            shutil.copyfile(ours, self.p(OURS_PATH))
            os.chmod(self.p(OURS_PATH), 0o755)
            # a DYNAMIC musl program since the libuci / libubus step (2026-10-14): musl's loader at /lib (no clash: uClibc's
            # is ld-uClibc.so.0) and its NEEDED closure in a directory of its own named by /etc/ld-musl-mips-sf.path —
            # stock2's uClibc /lib/libgcc_s.so.1 sits at the very name libuci / libubus / libubox NEED
            try:
                omcid_runtime.install(self.R, ours, build.toolchain, build.staging, libdir="/usr/lib/omcid-musl")
            except (FileNotFoundError, omcid_runtime.NotElf) as e:
                broken("OUR omcid's runtime libraries: %s" % e)
            self.omcid_md5 = __import__("hashlib").md5(open(ours, "rb").read()).hexdigest()
            # W1091 (TASKS #694): the persona library our omcid reads at every configuration load — THE BINARY'S OWN TREE's
            # (W1334 T5.3: it was this harness's tree's for every build, so `--ours-b` gave side A the library of B's tree);
            # a build outside any tree gets this harness's tree's, said so (ours_library_tree). Installed as the IMAGE
            # installs it (install_library: the package recipe's own lines, W1334 T12), never a list of this harness's
            top, self.library_from = ours_library_tree(ours)
            self.library_recipe = install_library(self.R, top, image_tree_of(a), getattr(a, "library", "") or None)
        if sabotage == "no-onu-dev":             # rc-2 self-test: the daemon cannot open /dev/onu0
            os.unlink(self.p("dev/onu0"))
        open(self.p("fix/feed/release"), "w").write("0")

    def p(self, rel):
        return os.path.join(self.R, rel.lstrip("/"))

    def ioctls_per_frame(self):
        """{k: [the GPON ioctl lines recorded after frame k was popped and before frame k+1 was]} (a thread may still
        be working on an earlier frame - the split is by time, INFERENCE per line)"""
        out, cur = {}, None
        for l in self.read("out/ioctl.log").decode("latin-1").splitlines():
            m = re.search(r" EVENT pop=(\d+) ", l)
            if m:
                cur = int(m.group(1))
                out[cur] = []
            elif cur is not None and " SEND " not in l and " EVENT " not in l and not NON_IOCTL.search(l):
                out[cur].append(l)
        return out

    def feed(self, frames):
        for k, fr in enumerate(frames):
            open(self.p("fix/feed/%04d.bin" % k), "wb").write(fr["frame"])
        # the driver's T-CONT table as PLOAM Assign_Alloc-ID left it before OMCI (omcidev_core.h, the STATE section)
        os.makedirs(self.p("fix/state"), exist_ok=True)
        open(self.p("fix/state/tcont_alloc"), "w").write("".join("%d\n" % a for a in ploam_alloc_ids(frames)))
        open(self.p("fix/state/dump"), "w").write("1\n")   # the state dumps at every pop and onu-fd close (st_dump)

    def feed_from(self, frames, at):
        """W1334 §5.2.1 F1: the feed re-written from position at (frames inserted there; none of them released yet)"""
        for k in range(at, len(frames)):
            open(self.p("fix/feed/%04d.bin" % k), "wb").write(frames[k]["frame"])

    def release(self, n):
        tmp = self.p("fix/feed/.release.tmp")
        open(tmp, "w").write(str(n))
        os.replace(tmp, self.p("fix/feed/release"))

    def read(self, rel):
        try:
            return open(self.p(rel), "rb").read()
        except OSError:
            return b""


def ploam_alloc_ids(frames):
    """the Alloc-IDs the OLT assigned by PLOAM before the session's OMCI (INFERENCE: every Alloc-ID a T-CONT Set provisions
    was assigned first - G.984.3 Assign_Alloc-ID precedes its use; the live unit's T-CONT table, 2026-10-14, holds the
    provisioned one in slot 0): every ME 262 Set's attr 1 (mask bit 0x8000), first-named first, without the unassigned
    values 0xff / 0xffff (>= 0x1000: the driver refuses it, gpe_tcont_set 0x2ae34)"""
    out = []
    for fr in frames:
        b = fr["frame"]
        if len(b) < 12 or (b[2] & 0x1f) != 8 or (b[4] << 8 | b[5]) != 262:
            continue
        c = b[10:] if b[3] == 0x0b else b[8:]                 # extended: 2-byte length, then the content
        if len(c) < 4 or not ((c[0] << 8 | c[1]) & 0x8000):
            continue
        a = c[2] << 8 | c[3]
        if a < 0x1000 and a != 0xff and a not in out:
            out.append(a)
    return out


def tx_lines(root):
    """every COMPLETE line of the daemon's send log: the line the daemon is writing while we read has no newline yet and is
    left for the next read (W825, 2026-10-20: a half-written hex field raised ValueError in stock2's r614_wacke_veip session)"""
    out = []
    for line in root.read("out/omci_tx.log").decode("latin-1").split("\n")[:-1]:
        parts = line.split()
        if len(parts) == 2:
            out.append(bytes.fromhex(parts[1]))
    return out


def wait_for(pred, timeout, step=0.05):
    t0 = time.time()
    while time.time() - t0 < timeout:
        v = pred()
        if v:
            return v
        time.sleep(step)
    return pred()


# ------------------------------------------------------------------ one session ---------------------------------
class SyslogSink:
    """an AF_UNIX datagram socket bound at <root>/dev/log (a pathname socket is found by inode, across the daemon's
    namespaces): both daemons' syslog lines land in <work>/<tag>.syslog (stock2 through uClibc syslog(), ours through
    slog - which falls back to /dev/kmsg, absent in the chroot, when nobody is bound here)"""
    def __init__(self, path, out):
        import socket
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        # bound by a RELATIVE name from its directory: a work dir under a deep scratch path exceeds sun_path's 108 bytes
        cwd = os.getcwd()
        os.chdir(os.path.dirname(path))
        try:
            self.sock.bind(os.path.basename(path))
        finally:
            os.chdir(cwd)
        self.sock.settimeout(0.2)
        self.out = open(out, "wb")
        self.stop = False
        self.th = threading.Thread(target=self.run, daemon=True)
        self.th.start()

    def run(self):
        while not self.stop:
            try:
                b = self.sock.recv(4096)
            except OSError:
                continue
            self.out.write(b.rstrip(b"\0\n") + b"\n")
            self.out.flush()

    def close(self):
        self.stop = True
        self.th.join(timeout=2)
        self.sock.close()
        self.out.close()


def _bind_rel(sock, path):
    """bind / connect an AF_UNIX socket by a RELATIVE name from its directory (sun_path is 108 bytes; work dirs are deep)"""
    cwd = os.getcwd()
    os.chdir(os.path.dirname(path))
    try:
        sock(os.path.basename(path))
    finally:
        os.chdir(cwd)


class UsockServer:
    """stock2's omci_usock_server protocol on a HOST thread (moved here from tools/omcid_fuzz/xsession.py, 2026-10-14, so every
    session runs at most two qemu processes — ubusd and the daemon): <root>/tmp/omci_usock, a 12-byte BE header {msg_id,
    len, result} + the NUL-terminated command; the ack = the same header with len 0 and result 0 (the protocol notes of our
    src/usock_server/usock_server.c, DATA — that applet left the image 2026-10-15, TASKS #610; it is in the repo history). Every command is kept (.cmds, with the time) and logged to `log`. The vendor
    server ran the command through omsh, which only logged it and answered 0 too (INFERENCE: the same reply). Since the
    libuci / libubus step OUR omcid sends nothing here; stock2 sends "ifconfig exc up", ME 134's "ifup …" and env writes."""
    def __init__(self, path, log):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        _bind_rel(self.sock.bind, path)
        self.sock.listen(16)
        self.sock.settimeout(0.2)
        self.log = open(log, "w")
        self.cmds = []
        self.n = 0
        self.stop = False
        self.th = threading.Thread(target=self.run, daemon=True)
        self.th.start()

    def _recv(self, c, n):
        b = b""
        while len(b) < n:
            x = c.recv(n - len(b))
            if not x:
                break
            b += x
        return b

    def run(self):
        while not self.stop:
            try:
                c, _ = self.sock.accept()
            except OSError:
                continue
            try:
                c.settimeout(2)
                h = self._recv(c, 12)
                if len(h) == 12:
                    mid, ln, _ = struct.unpack(">IIi", h)
                    body = self._recv(c, ln) if ln < 257 else b""
                    self.n += 1
                    cmd = body.rstrip(b"\0").decode("latin-1")
                    self.cmds.append((time.time(), cmd))
                    self.log.write("%d %r\n" % (mid, cmd))
                    self.log.flush()
                    c.sendall(struct.pack(">IIi", mid, 0, 0 if (mid == 1 and ln < 257) else -1))
            except OSError:
                pass
            finally:
                c.close()

    def close(self):
        self.stop = True
        self.th.join(timeout=2)
        self.sock.close()
        self.log.close()


# ---- the ubus wire (libubus / ubusd, big endian: ubusmsg.h), just enough for a fake netifd ----
UM_HELLO, UM_STATUS, UM_DATA, UM_INVOKE, UM_ADD_OBJECT, UM_REMOVE_OBJECT = 0, 1, 2, 5, 6, 7
UA_STATUS, UA_OBJPATH, UA_OBJID, UA_METHOD, UA_SIGNATURE, UA_DATA = 1, 2, 3, 4, 6, 7


def _ub_attr(aid, payload, ext=False):
    n = 4 + len(payload)
    return struct.pack(">I", (0x80000000 if ext else 0) | (aid << 24) | n) + payload + b"\0" * ((4 - n % 4) % 4)


def _ub_bm(typ, name, payload):
    hdr = struct.pack(">H", len(name)) + name.encode() + b"\0"
    hdr += b"\0" * ((4 - len(hdr) % 4) % 4)
    return _ub_attr(typ, hdr + payload, ext=True)


def _ub_attrs(buf):
    """[(id, ext, payload)] of the blob attributes in buf"""
    out, off = [], 0
    while off + 4 <= len(buf):
        h, = struct.unpack(">I", buf[off:off + 4])
        n = h & 0xffffff
        if n < 4 or off + n > len(buf):
            break
        out.append(((h >> 24) & 0x7f, bool(h & 0x80000000), buf[off + 4:off + n]))
        off += (n + 3) & ~3
    return out


def _ub_array(buf):
    """a blobmsg array's items (strings decoded) — add_dynamic's list options (ip6addr, dns)"""
    out = []
    for typ, ext, p in _ub_attrs(buf):
        if not ext or len(p) < 3:
            continue
        nl, = struct.unpack(">H", p[:2])
        hl = (2 + nl + 1 + 3) & ~3
        v = p[hl:]
        out.append(v.split(b"\0")[0].decode("latin-1") if typ == 3 else v.hex())
    return out


def _ub_table(buf):
    """a blobmsg table's fields as {name: value} (strings decoded, int32 as int, nested tables recursed)"""
    out = {}
    for typ, ext, p in _ub_attrs(buf):
        if not ext or len(p) < 3:
            continue
        nl, = struct.unpack(">H", p[:2])
        name = p[2:2 + nl].decode("latin-1")
        hl = (2 + nl + 1 + 3) & ~3
        v = p[hl:]
        out[name] = v.split(b"\0")[0].decode("latin-1") if typ == 3 else \
            struct.unpack(">i", v[:4])[0] if typ == 5 and len(v) >= 4 else _ub_table(v) if typ == 2 else \
            _ub_array(v) if typ == 1 else v.hex()
    return out


DYNAMIC_IFACES = ("omci_host", "omci_host6")      # omcid_net_ops.h OMCID_NET_IPHOST / OMCID_NET_IPHOST6


class FakeNetifd:
    """a HOST thread playing netifd on the chroot's ubusd (TASKS #375, the libuci / libubus step, 2026-10-14): the objects
    /sbin/ifup talks to — "network" (reload), "network.interface" (up / down {interface}) and "network.interface.<if>" for
    each `config interface` of the chroot's /etc/config/network — each answering every call with status 0 and RECORDING it
    (.calls: (time, object path, method, {argument fields})). stock2's ifup goes to its usock shell as text (UsockServer),
    which cli_xdiff maps to the same calls by /sbin/ifup's own definition (IFUP_CALLS). OUR omcid (TASKS #675,
    OMCID-FIX(ip host via netifd)) calls "network" add_dynamic {name, options} and "network.interface.<dyn>" remove for the
    OLT's dynamic interfaces DYNAMIC_IFACES. Their objects live as netifd's do (r684 part IH4): added by an add_dynamic before
    its answer (netifd_add_dynamic -> interface_add -> netifd_ubus_add_interface), removed after a remove's answer — so OUR
    glue's lookups see what a unit's would (it sends a remove only for an interface netifd has, and a changed add as remove,
    then add once the object has left ubusd). A python thread, so a session stays at two qemu processes."""
    def __init__(self, sock_path, ifaces, log):
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        _bind_rel(self.s.connect, sock_path)
        self.s.settimeout(5)
        self.buf = b""
        self.seq = 0
        self.ids = {}
        self.calls = []
        self.log = open(log, "w")
        if self._recv_msg()[0] != UM_HELLO:
            raise OSError("no ubus HELLO")
        sig_if = _ub_bm(2, "up", b"") + _ub_bm(2, "down", b"") + _ub_bm(2, "status", b"")
        sig_iface = _ub_bm(2, "up", _ub_bm(5, "interface", struct.pack(">I", 3))) + \
            _ub_bm(2, "down", _ub_bm(5, "interface", struct.pack(">I", 3)))
        sig_net = _ub_bm(2, "reload", b"") + _ub_bm(2, "add_dynamic", b"")
        sig_dyn = sig_if + _ub_bm(2, "remove", b"")
        self.sig_dyn = sig_if + _ub_bm(2, "remove", b"")
        self.later = []                    # messages read while waiting for ubusd's answer to our own request
        objs = [("network", sig_net), ("network.interface", sig_iface)] + \
            [("network.interface." + i, sig_if) for i in ifaces if i not in DYNAMIC_IFACES]
        for path, sig in objs:
            self._add_object(path, sig)
        self.s.settimeout(0.2)
        self.stop = False
        self.th = threading.Thread(target=self.run, daemon=True)
        self.th.start()

    def _own(self, typ, blob):
        """one request of ours to ubusd -> its DATA attributes; other messages meanwhile are kept for run()"""
        self.seq = (self.seq + 1) & 0xffff
        self._send(typ, self.seq, 0, blob)
        data, end = [], time.time() + 10
        while True:
            try:
                t, sq, peer, attrs = self._recv_msg()
            except socket.timeout:
                if time.time() > end:
                    raise OSError("ubusd did not answer the fake netifd's own request")
                continue
            if sq != self.seq or t not in (UM_STATUS, UM_DATA):
                self.later.append((t, sq, peer, attrs))
                continue
            if t == UM_DATA:
                data += attrs
            else:
                st = {aid: p for aid, _e, p in attrs}.get(UA_STATUS, b"\0\0\0\0")
                return data, struct.unpack(">I", st[:4])[0]

    def _add_object(self, path, sig):
        data, st = self._own(UM_ADD_OBJECT, _ub_attr(UA_OBJPATH, path.encode() + b"\0") + _ub_attr(UA_SIGNATURE, sig))
        oid = next((struct.unpack(">I", p[:4])[0] for aid, _e, p in data if aid == UA_OBJID), None)
        if st or not oid:
            raise OSError("ubusd refused object %s" % path)
        self.ids[oid] = path
        return oid

    def _send(self, typ, seq, peer, blob):
        self.s.sendall(struct.pack(">BBHI", 0, typ, seq, peer) + _ub_attr(0, blob))

    def _recv_msg(self):
        while True:
            if len(self.buf) >= 12:
                n = struct.unpack(">I", self.buf[8:12])[0] & 0xffffff
                if len(self.buf) >= 8 + n:
                    m, self.buf = self.buf[:8 + n], self.buf[8 + n:]
                    _v, t, sq, peer = struct.unpack(">BBHI", m[:8])
                    return t, sq, peer, _ub_attrs(m[12:8 + n])
            x = self.s.recv(65536)
            if not x:
                raise OSError("ubusd closed the connection")
            self.buf += x

    def run(self):
        while not self.stop:
            try:
                t, sq, peer, attrs = self.later.pop(0) if self.later else self._recv_msg()
            except socket.timeout:
                continue
            except OSError:
                break
            if t != UM_INVOKE:
                continue
            a = {aid: p for aid, _e, p in attrs}
            oid = struct.unpack(">I", a[UA_OBJID][:4])[0] if UA_OBJID in a else 0
            meth = a.get(UA_METHOD, b"").split(b"\0")[0].decode("latin-1")
            args = _ub_table(a[UA_DATA]) if UA_DATA in a else {}
            call = (time.time(), self.ids.get(oid, "?%d" % oid), meth, args)
            self.calls.append(call)
            self.log.write("%s %s %s\n" % (call[1], meth, json.dumps(args, sort_keys=True)))
            self.log.flush()
            path = self.ids.get(oid, "")
            try:
                dyn = args.get("name") if path == "network" and meth == "add_dynamic" else None
                if dyn in DYNAMIC_IFACES and "network.interface." + dyn not in self.ids.values():
                    self._add_object("network.interface." + dyn, self.sig_dyn)     # before the answer, as netifd
                self._send(UM_STATUS, sq, peer, _ub_attr(UA_STATUS, struct.pack(">I", 0)) +
                           _ub_attr(UA_OBJID, struct.pack(">I", oid)))
                if meth == "remove" and path[len("network.interface."):] in DYNAMIC_IFACES:
                    self._own(UM_REMOVE_OBJECT, _ub_attr(UA_OBJID, struct.pack(">I", oid)))    # after it, as netifd
                    self.ids.pop(oid, None)
            except OSError:
                break

    def close(self):
        self.stop = True
        self.th.join(timeout=2)
        self.s.close()
        self.log.close()


def ifup_calls(ifname, ifaces):
    """/sbin/ifup <if> as the ubus calls it makes (DATA: the script, identical on stock2 and our image — sysglue/ubus_glue.c's
    head): network reload; network.interface.<if> looked up (absent: stop); network.interface down + up {interface}"""
    calls = [("network", "reload", {})]
    if ifname in ifaces:
        calls += [("network.interface", "down", {"interface": ifname}), ("network.interface", "up", {"interface": ifname})]
    return calls


def uci_interfaces(path):
    """the `config interface '<name>'` sections of a UCI file"""
    out = []
    for l in open(path, encoding="latin-1"):
        m = re.match(r"\s*config\s+interface\s+'?([A-Za-z0-9_]+)'?", l)
        if m:
            out.append(m.group(1))
    return out


LIVE = types.SimpleNamespace(usock=None, netifd=None, ifaces=[], pr=None)   # the running session's host helpers and its box
# process (pr: the box's unshare, which execs on into the daemon; cli_xdiff enters its namespaces for @netns) — cli_xdiff reads them


def session(a, build, work, frames, tag, fixtures=None, ours=None, sabotage=None, prep=None, steps=None, argv_mode=None,
            grow=None):
    """one daemon run: stock2's omcid (ours=None) or OUR instrumented omcid (ours=<ELF>), same chroot, same helpers,
    same feed. The result dict carries per frame the reply and the GPON ioctls it triggered. TASKS #620: prep(root) runs
    after the chroot is laid out and before anything starts; steps = [(k, fn)]: fn(root, pr, res) runs after frame k's
    work and before frame k+1 is released (the config-change step); argv_mode overrides --ours-argv for this session.
    W1334 §5.2.1 F1: grow(k, frame, reply, frames) -> (at, [frames]) | None, after frame k is answered: frames to feed at
    position at (> k, not yet released) — each frame keeps its recorded index as `k0` (a fed one: the index of the frame it
    follows), the steps after it move with it"""
    root = Root(a, build, os.path.join(work, tag), a.mib, fixtures, ours=ours, sabotage=sabotage)
    steps = list(steps or ())
    if grow:
        for i, f in enumerate(frames):
            f.setdefault("k0", i)
    root.feed(frames)
    if prep:
        prep(root)
    if getattr(a, "ext_vlan_state", False):     # opt-in (#604, 2026-10-15): the fake driver keeps the ext-VLAN entries
        open(root.p("fix/state/ext_vlan"), "w").write("1\n")   # (omcidev_core.h, the EXT-VLAN STATE section)
    if ours and getattr(a, "ours_mutant", ""):   # the ledger's mutant: omcidev_wrap.c reads it at ours's first GPON call
        open(root.p("fix/ours_mutant"), "w").write(a.ours_mutant)
    # (getattr: cli_xdiff builds its own namespace, without --omcc — its sessions run at omcid.sh's default 160; W802 found
    # every cli_xdiff run dying here with an AttributeError since --omcc was added)
    opts = ["-d", str(a.debug_level), "-p", "/etc/mibs/" + a.mib, "-o", str(getattr(a, "omcc", 160)), "-i", "0"] + \
           (["-g1"] if a.lct else []) + ["-l", "/tmp/log/omcid_debug"]
    if ours:
        # OUR omcid parses stock2's options (src/omcid/omcid_startup.c omcid_opts_parse, the framework branch): it gets
        # the SAME argv, so --mib/--lct reach both daemons; --ours-argv none = the old bare start (a main(void) daemon)
        mode = argv_mode or a.ours_argv
        argv = ["/" + OURS_PATH] + (opts if mode == "stock2" else ["-o", str(getattr(a, "omcc", 160))] if mode == "omcc" else [])
    else:
        argv = ["/" + OMCID] + opts
    env = {"PATH": "/bin:/usr/bin:/opt/lantiq/bin", "QEMU_CPU": QCPU}
    if a.strace:
        env["QEMU_STRACE"] = "1"
    so, se = open(os.path.join(work, tag + ".stdout"), "wb"), open(os.path.join(work, tag + ".stderr"), "wb")
    sink = SyslogSink(root.p("dev/log"), os.path.join(work, tag + ".syslog"))
    # what omcid talks to beside the driver: stock2's ubusd in its own box on the same root (an AF_UNIX pathname socket is
    # found by inode, across namespaces; O3-O5: without it stock2's "Failed to connect to ubus!" -> "Ubus init failed!" ->
    # the daemon shuts down), and two HOST threads (2026-10-14, so a session is two qemu processes, not three): the usock
    # server (O8: stock2 runs "ifconfig exc up", ME 134's ifup and its env writes through /tmp/omci_usock; without it "exc
    # ifup failed" -> MCC init failed -> shutdown) and a fake netifd on that ubusd (the objects /sbin/ifup calls — OUR omcid
    # asks netifd over libubus since the libuci / libubus step). Both record what they receive (LIVE, cli_xdiff reads it).
    helpers = []
    # ubusd (stock2's, or the image's — R6, api_xdiff.py) on /var/run/ubus.sock, the path stock2's libubus and our glue both
    # find; image_box.start_ubusd returns once it answers (W1286)
    try:
        helpers.append(image_box.start_ubusd(box_of(root.R), sock="var/run/ubus.sock", timeout=30,
                                             log=os.path.join(work, "%s.ubusd.out" % tag),
                                             env={"PATH": "/bin:/sbin:/usr/bin", "QEMU_CPU": QCPU}))
    except image_box.BoxBroken as e:
        sink.close()
        broken("ubusd: %s" % e)
    LIVE.usock = UsockServer(root.p("tmp/omci_usock"), os.path.join(work, tag + ".usock.cmds"))
    LIVE.ifaces = uci_interfaces(root.p("etc/config/network"))
    try:
        LIVE.netifd = FakeNetifd(root.p("var/run/ubus.sock"), LIVE.ifaces, os.path.join(work, tag + ".netifd.calls"))
    except OSError as e:
        for h in helpers:
            if h.poll() is None:
                os.killpg(h.pid, signal.SIGKILL)
        LIVE.usock.close()
        sink.close()
        broken("the fake netifd could not register on ubusd: %s" % e)
    # the daemon's stdout on a pty: uClibc line-buffers a tty, so its debug lines reach the file as they are printed (a
    # pipe is fully buffered and the process never exits cleanly from the sleeping SIGSEGV handler - nothing would arrive)
    mfd, sfd = pty.openpty()
    # -n: a network namespace OWNED by the user namespace, so omcid's multicast control (MCC) can open its
    # socket(PF_PACKET, SOCK_RAW, ETH_P_ALL): in the host's netns it gets EPERM, "OMCI MCC init failed", omci_init -1 and
    # the daemon shuts itself down (README OBSTACLES O7). The new netns has only `lo` (no lct0/host interfaces).
    # The netdevs omcid opens by NAME, created as dummies inside that netns before the chroot (host `ip`, outside it):
    #   exc  - MCC's raw socket is bound to it: SIOCGIFINDEX "exc" failed -> MCC init failed -> shutdown (O7)
    #   host - ME 134 (IP host config data) reads its MAC with SIOCGIFHWADDR "host" (ENODEV -> attribute get error)
    #   lct0 - the LCT netdev of -g1 (network.lct.ifname)
    # MACs: stock2's /etc/config/network (host ac:9a:96:00:02:00, lct ac:9a:96:00:04:00); exc a fixed local address.
    links = [("exc", "02:00:00:00:00:01"), ("host", "ac:9a:96:00:02:00"), ("lct0", "ac:9a:96:00:04:00")]
    setup = "; ".join("%s link add %s address %s type dummy && %s link set %s up" % (IP, n, m, IP, n) for n, m in links)
    # W1248: a traced daemon runs on the pinned qemu (strace_qemu: the host's 11.1.2 crashes in its own tracer)
    pr = box_of(root.R, netns=True, qemu=strace_qemu() if a.strace else None).popen(
        argv, pre="%s; %s link set lo up" % (setup, IP), stdin=subprocess.DEVNULL, stdout=sfd, stderr=se, env=env)
    LIVE.pr = pr
    os.close(sfd)

    def pump():
        while True:
            try:
                b = os.read(mfd, 65536)
            except OSError:
                break
            if not b:
                break
            so.write(b)
            so.flush()
    th = threading.Thread(target=pump, daemon=True)
    th.start()
    res = {"tag": tag, "side": "ours" if ours else "stock2", "argv": argv, "omcid_md5": root.omcid_md5,
           "library": root.library_from, "library_recipe": root.library_recipe, "frames": [],
           "pid": pr.pid,                       # = the daemon's: unshare and sh exec, chroot execs it (one process; no PID ns)
           "loop": False, "exit": None, "stopped": None,
           "logs": [os.path.join(work, tag + ".stdout"), root.p("tmp/log/omcid_debug")]}   # classify()'s log evidence
    try:
        wait_for(lambda: b"SELECT-WAIT" in root.read("out/ioctl.log") or pr.poll() is not None, a.start_timeout)
        res["select_wait"] = b"SELECT-WAIT" in root.read("out/ioctl.log")
        if not res["select_wait"]:
            time.sleep(0.5)
            return root, res
        # the receive loop is up before the MIB is: omcid's main thread keeps creating the template's MEs (hundreds of
        # GPE ioctls) after the event thread first waits. Release nothing until the ioctl stream has been QUIET for
        # --quiet seconds, so the startup list is the whole startup and frame 0 meets a finished MIB.
        last, t_last = -1, time.time()
        while time.time() - t_last < a.quiet and pr.poll() is None:
            n = len(root.read("out/ioctl.log"))
            if n != last:
                last, t_last = n, time.time()
            time.sleep(0.2)
        # the loop is REACHED when, after the startup went quiet, the daemon is alive and did not report a failed init
        # (the receive thread waits in select() from the start, so SELECT-WAIT alone cannot tell: O6-O8 all had it)
        logs = root.read("tmp/log/omcid_debug") + open(os.path.join(work, tag + ".stdout"), "rb").read()
        res["init_failed"] = b"initialize failed" in logs or b"Segmentation fault" in logs
        res["loop"] = pr.poll() is None and not res["init_failed"]
        if not res["loop"]:
            return root, res
        # stock2's action thread answers only within its action timeout (ctx+4404, 900 ms: "service_action - action event
        # wait timeout" -> NO reply, and a frame arriving meanwhile is dropped @0x40a06a): under qemu an OLT-G Set (two
        # popen'd fw_printenv / fw_setenv) or a MIB reset outlasts it, which the real unit does not (r605 k209 / k210,
        # fs_r647 k522 / k523 answered in the recordings). Both daemons get `ats <ms>` through the command pipe first
        res["ats"] = set_action_timeout(root, getattr(a, "action_timeout", 0))
        silent = 0
        for k, fr in enumerate(frames):
            n_tx = len(tx_lines(root))
            if sabotage != "no-release":         # rc-2 self-test: nothing is ever released, so nothing can be popped
                root.release(k + 1)
            popped = wait_for(lambda: ("EVENT pop=%d " % k).encode() in root.read("out/ioctl.log"), a.frame_timeout)
            want_reply = fr.get("expect_reply", True)
            reply = None
            if popped:
                def got():
                    for m in tx_lines(root)[n_tx:]:
                        if len(m) >= 8 and struct.unpack(">H", m[:2])[0] == fr["tci"] and m[2] & 0x20:
                            return m
                    return None
                reply = wait_for(got, a.frame_timeout if want_reply else a.noreply_wait)
                # the frame is DONE only when the daemon's driver traffic has gone quiet: stock2 answers some requests
                # first and drives the GPE afterwards (ME 171 / 309 tables: GPE_TABLE_ENTRY_GET/SET after the reply),
                # and a frame's ioctl list is split by time at the next pop - without this wait the same calls landed
                # in frame k on one run and k+1 on the next (phase 3, 2026-10-14: stock2 vs stock2, 8 of 427 frames)
                # a request that arms a 1-s TIMER (a Test: the result thread / loop timer; a Create / Set of ME 309 /
                # 65531: the subscriber refresh @0x41d7da) gets it fired inside ITS frame on both daemons: without this the
                # timer's calls land before or after the next request's own by feed pacing alone (#375 phase 3b:
                # anime4000 k273 / k274, multivlan k665, fs_r647 k511 / k512)
                if a.frame_quiet > 0 and timer_frame(fr["frame"]):
                    time.sleep(TIMER_SETTLE)
                if a.frame_quiet > 0:
                    lp = root.p("out/ioctl.log")
                    last, t_last, t0 = -1, time.time(), time.time()
                    while time.time() - t_last < a.frame_quiet and time.time() - t0 < 3.0:   # a poller cannot stall it
                        n = os.path.getsize(lp) if os.path.exists(lp) else 0
                        if n != last:
                            last, t_last = n, time.time()
                        time.sleep(0.02)
            if popped and fr.get("pause_after"):     # a hand feed's `pause S` (W878 / W879): real time, before this frame's
                time.sleep(fr["pause_after"])        # outgoing messages are read, so what the daemons send meanwhile is this frame's
            if grow and popped and reply:
                add = grow(k, fr, reply, frames)
                if add:
                    at, new = add
                    frames[at:at] = new
                    root.feed_from(frames, at)
                    steps = [(sk + len(new) if sk >= at else sk, fn) for sk, fn in steps]
                    res.setdefault("grown", []).append({"after_k": k, "at": at, "n": len(new)})
            # --cli SEQ:CMD — a local CLI write through omcid's command line (e.g. `meads 47 257 3 0b`; the corpus
            # runner replays a report's recorded recipe writes this way) issued after the LAST fed frame whose recording seq is <= SEQ, before the next frame;
            # its driver calls land in this frame's list (calls are attributed by pop); the replies are in res["cli"]
            nxt = next((f.get("rec_seq") for f in frames[k + 1:] if not f.get("synthetic")), None)
            for cs, cmd in cli_due(a, fr.get("rec_seq"), nxt):
                rep = cli_send(root, cmd, a.frame_quiet)
                res.setdefault("cli", []).append({"after_k": k, "after_seq": fr.get("rec_seq"), "seq": cs, "cmd": cmd,
                                                  "reply": rep})
            extra = [m.hex() for m in tx_lines(root)[n_tx:] if m != reply]
            res["frames"].append({"k": k, "rec_seq": fr.get("rec_seq"), "tci": fr["tci"], "label": fr.get("label", ""),
                                  "frame": fr["frame"].hex(), "popped": bool(popped),
                                  "reply": reply.hex() if reply else None, "other_tx": extra})
            if grow:
                res["frames"][-1]["k0"] = fr.get("k0")
                if fr.get("synthetic"):
                    res["frames"][-1]["synthetic"] = True
            if pr.poll() is not None:
                res["stopped"] = "the daemon exited after frame %d" % k
                break
            if not popped:                       # frame k is still queued: no later frame can be popped before it
                res["stopped"] = "frame %d was never read from the event FIFO" % k
                break
            silent = silent + 1 if (want_reply and not reply) else 0
            if a.max_silent and silent >= a.max_silent:
                res["stopped"] = "%d consecutive requests without a reply (--max-silent), last k%d" % (silent, k)
                break
            for sk, fn in steps:                     # TASKS #620: a step between frame k and frame k+1
                if sk == k:
                    fn(root, pr, res)
            if pr.poll() is not None:
                res["stopped"] = "the daemon exited after the step that followed frame %d" % k
                break
        time.sleep(a.settle)
        per = root.ioctls_per_frame()
        for f in res["frames"]:
            f["ioctls"] = per.get(f["k"], [])
    finally:
        n_term = len(root.read("out/ioctl.log").decode("latin-1").splitlines())
        res["ioctl_lines_at_term"] = n_term     # where the SIGTERM teardown begins in out/ioctl.log (a reader cuts there)
        res["killed"] = False
        if pr.poll() is None:
            pr.send_signal(signal.SIGTERM)
            try:
                pr.wait(timeout=getattr(a, "term_timeout", 30.0))   # cli_xdiff builds its own namespace
            except subprocess.TimeoutExpired:
                os.killpg(pr.pid, signal.SIGKILL)
                pr.wait()
                res["killed"] = True
        res["exit"] = pr.returncode
        # THE TEARDOWN: the GPON calls the daemon made after SIGTERM (its shutdown: every ME's shutdown handler through
        # mib_destroy, then the api tail); and the driver's modelled state at the last pop and after the last onu fd
        # was closed (omcidev_core.h st_dump)
        res["teardown"] = [l for l in root.read("out/ioctl.log").decode("latin-1").splitlines()[n_term:]
                           if " SEND " not in l and " EVENT " not in l and not NON_IOCTL.search(l)]
        res["state_pop"] = root.read("out/state_pop.txt").decode("latin-1")
        res["state_close"] = root.read("out/state_close.txt").decode("latin-1")
        for hp in helpers:
            if hp.poll() is None:
                hp.send_signal(signal.SIGTERM)
                try:
                    hp.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    os.killpg(hp.pid, signal.SIGKILL)
                    hp.wait()
        res["usock_cmds"] = [c for _t, c in LIVE.usock.cmds]
        res["netifd_calls"] = [c[1:] for c in LIVE.netifd.calls]
        # TASKS #632 N2.0 (d): every U-Boot env WRITE the daemon attempted — OUR omcid execs /usr/sbin/fw_setenv by argv (the
        # omsh stub logs `[argv0:fw_setenv][name][value]` in /out/stublog); stock2's execlp("fw_setenv") finds no such
        # program on its PATH here (it is recorded only when it goes through /bin/sh or the usock root shell) — and what the
        # daemon left in OUR olt_type store (/etc/omci-ng/olt_type, OMCID-FIX(olt type not in the env))
        res["env_writes"] = env_writes_of(root, res["usock_cmds"])
        res["env_reads"] = env_reads_of(root)
        ot = root.p("etc/omci-ng/olt_type")
        res["olt_type_file"] = open(ot, errors="replace").read() if os.path.isfile(ot) else None
        es = root.p("etc/omci-ng/ploam_emergency_stop_state")        # TASKS #632 (b): the O7 latch (no session drives O7)
        res["estop_file"] = open(es, errors="replace").read() if os.path.isfile(es) else None
        LIVE.netifd.close()
        LIVE.usock.close()
        th.join(timeout=2)
        try:
            os.close(mfd)
        except OSError:
            pass
        so.close()
        se.close()
        sink.close()
    return root, res


def ioctl_summary(root):
    """the whole /out/ioctl.log, in order (startup, SELECT-WAIT, the per-frame EVENT/SEND lines and what they triggered)"""
    lines = root.read("out/ioctl.log").decode("latin-1").splitlines()
    return lines


TRUSTED = ("RAW", "TEXT", "G988", "SNAP")      # an encoding whose every byte the recording, the standard or a valid snapshot fixes

# reply attributes the harness's FIXTURES decide (driver state, the U-Boot env, the GTC serial number), not the request:
#  PPTP Ethernet UNI attr 7 Configuration ind = the LAN link's speed/duplex (G.988 9.5.1), from the driver (the LAN port
#  fixture is the spare's, link down); ME 7 attrs 1-4 = the image versions and flags (stock2 reads them through fw_printenv:
#  /fix/sh.map, the spare's env); ONU-G attrs 1-2 = vendor id / version (stock2 reads FIO_GTC_SERIAL_NUMBER_GET, answered
#  zeros - "SPGA" is its fallback, INFERENCE); ONU2-G attr 1 = the equipment id (gpon config / U-Boot env, the spare's)
ENV_ATTRS = {(11, 7): "PPTP UNI Configuration ind (the LAN link)", (7, 1): "ME 7 Version", (7, 2): "ME 7 Is committed",
             (7, 3): "ME 7 Is active", (7, 4): "ME 7 Is valid", (256, 1): "ONU-G Vendor id", (256, 2): "ONU-G Version", (256, 3): "ONU-G Serial number",
             (257, 1): "ONU2-G Equipment id"}
# what the tester's omcid.sh MIB PATCHES change (only attributed when the tester's syslog shows "Patching MIB:" lines):
# the uploaded MIB's shape (pon_slot renumbers the slot-based instances; veip_layout; ME 158 removed shifts every later
# upload command) and VEIP's TCP/UDP pointer (veip_layout prx126 = 0xffff)
TEMPLATE_FIELDS = {"up_inst", "up_cls", "up_mask", "upload_count"}
# the PM history data classes (G.988 9.x "... PM history data" / "performance monitoring history data" / the extended PM
# MEs; trace_dec.c's class names): their attribute values are the driver's COUNTERS
PM_CLASSES = {24, 51, 52, 89, 267, 276, 292, 293, 296, 312, 321, 322, 334, 341, 343, 425}
PATCH_ATTRS = {(329, 4): "VEIP TCP/UDP pointer"}
# evidence in the daemon's OWN log (stock2's [omcid]/[omcia] lines, -d 3), per ME: (pattern, the cause it names)
LOG_EVIDENCE = (
    (re.compile(r"ME +ERR: (\d+)@(\d+) DRV ERR\(-?\d+\)"), "driver model: stock2 logged DRV ERR on this ME (a driver call "
     "the fake driver answered differently from the tester's driver)"),
    (re.compile(r'Can\'t create "[^"]*" \((\d+)\) with instance id = (\d+), SBC validation error'),
     "SBC validation: a set-by-create pointer names an ME this MIB lacks"),
)
CTX = {"patches": [], "evidence": {}, "midsession": False, "created": set()}   # per run: the tester's MIB patches, the
# daemon's log evidence, whether the feed starts mid-session (a wrapped ring without a MIB reset), the MEs the feed creates


def mib_patches(recording):
    """the tester's omcid.sh MIB patches, from the report's own syslog (DATA: "[omcid]: Patching MIB: ..." lines)"""
    out = []
    d = os.path.dirname(os.path.abspath(recording))
    for n in ("run-syslog.scrubbed.txt", "system-logread.scrubbed.txt"):
        try:
            for l in open(os.path.join(d, n), encoding="utf-8", errors="replace"):
                m = re.search(r"Patching MIB: (.*)$", l)
                if m and m.group(1).strip() not in out:
                    out.append(m.group(1).strip())
        except OSError:
            pass
    return out


def log_evidence(paths):
    ev = {}
    for p in paths:
        try:
            txt = open(p, "rb").read().decode("latin-1")
        except OSError:
            continue
        for rx, why in LOG_EVIDENCE:
            for m in rx.finditer(txt):
                ev.setdefault((int(m.group(1)), int(m.group(2))), why)
    return ev


def classify(fr, rec, rows=(), state=None):
    """why a reply may differ from the recorded one, before any daemon is blamed (README "PHASE 3"), first match wins:
      lib_hook      the recorded reply was rewritten by a rule / lib_hook injected a write into this ME (its answer is in
                    the recording, its request is not). TASKS #632 N2.6: a recording from omcid's own log carries the
                    message omcid made before the rule ("[before: …]") — then the class is "rule: … ours equals the log's
                    before-image" when OUR reply equals it byte for byte (volatile attributes aside), and UNEXPLAINED when not
      encoder fill  the request (or an earlier write to its ME) was filled from a superseded snapshot, a substitution or
                    zeros (its TRUST)
      cascade       an earlier write to the same ME already got a different result here (or, for ONU data's MIB data
                    sync, any earlier write did: it counts successful writes)
      environment   the daemon's own log names the cause on this ME (DRV ERR / SBC validation); every differing field is a
                    FIXTURE value (ENV_ATTRS); the tester's MIB patches (shape, VEIP pointer, an instance that exists in
                    one MIB only) - attributed only when the tester's syslog shows them
    None = UNEXPLAINED. rows = compare()'s rows, all of them; state = compare_session's per-session memory."""
    state = state if state is not None else {"me": {}, "any": None}
    bad = [r for r in rows if r[3] == "DIFF"]
    key = (fr.get("cls"), fr.get("inst"))
    if rec and "[changed by a rule" in rec["text"]:
        if rec.get("before") is None:           # a recording before TASKS #632 N2.6: nothing tells what omcid made
            return "lib_hook: the recorded reply was rewritten by a rule"
        # N2.6, omcid's log: the reply omcid made is in the record — explained only when OURS equals it
        if any(r[0] == "before-image" and r[3] == "=" for r in rows):
            return "rule: the recorded reply was rewritten by a rule; ours equals the log's before-image"
        if any(r[0] == "before-image" for r in rows):
            return None                         # ours differs from what omcid made: UNEXPLAINED
    if fr.get("lib_hook_me"):
        return "lib_hook: an injected write touched this ME"
    t = fr.get("trust") or fr.get("verdict") or "TEXT"
    if t not in TRUSTED:
        return "encoder fill: %s" % t
    if key in state["me"] and fr.get("act") != 4:
        return "cascade: the write at k%d to this ME already differed" % state["me"][key]
    if key == (2, 0) and fr.get("act") == 9 and state["any"] is not None and all(r[0].startswith("attr1 ") for r in bad):
        return "cascade: MIB data sync counts successful writes (k%d already differed)" % state["any"]
    if CTX.get("midsession") and key not in CTX.get("created", ()) and \
            any(r[0] == "result" and r[1] == 5 and r[2] != 5 for r in bad):
        return "environment: the ME was created before the recording begins (the ring had lost the provisioning)"
    ev = CTX["evidence"].get(key)
    if ev:
        return "environment: " + ev + (" [the tester's MIB patches: %s]" % "; ".join(CTX["patches"])
                                       if "SBC" in ev and CTX["patches"] else "")
    cls = fr.get("cls")
    for r in rows:                      # an upload-next reply's attributes belong to the UPLOADED ME
        if r[0] == "up_cls" and r[3] == "=":
            cls = r[1]
    patches = CTX["patches"]
    if patches and any(r[0] in TEMPLATE_FIELDS for r in bad):
        return "environment: the tester's MIB patches (%s) - the uploaded MIB's shape" % "; ".join(patches)
    if patches and fr.get("act") in (8, 9, 6) and any(r[0] == "result" and {r[1], r[2]} == {0, 5} for r in bad):
        return "environment: the tester's MIB patches (%s) - the instance exists in one MIB only" % "; ".join(patches)
    if [r[0] for r in bad] == ["bytes"] and fr.get("act") in (9, 28) and fr.get("cls") in PM_CLASSES:
        # a raw recording's PM read: same result and mask, only the counter VALUES differ - the fake driver's counters
        # are zeros, the unit's counted traffic
        return "environment: driver counters (a PM history ME's values: the fake driver counts nothing)"
    names = set()
    for r in bad:
        if r[0] == "bytes" and len(bad) > 1:   # a raw recording's whole-reply row: explained by the field rows beside it
            continue
        m = re.match(r"^attr(\d+) ", r[0])
        k = (cls, int(m.group(1))) if m else None
        if k in ENV_ATTRS:
            names.add(ENV_ATTRS[k])
        elif k in PATCH_ATTRS and patches:
            names.add(PATCH_ATTRS[k] + " (the tester's MIB patches)")
        else:
            return None
    if names:
        return "environment: fixture/config values - " + ", ".join(sorted(names))
    return None


def compare_readback(fr, d, key="readback"):
    """a readback (or mibcompare) Get's answer vs the snapshot values it carries: rows (attr, ours, snapshot, verdict)"""
    rows = []
    if d.get("action") != 9 or d.get("result") != 0:
        return [("%s result" % key, d.get("result"), 0, "DIFF")]
    vals, off = d.get("values", b""), 0
    exp = fr[key]
    for n in sorted(int(k) for k in exp):
        want = bytes.fromhex(exp[str(n)] if str(n) in exp else exp[n])
        got = vals[off:off + len(want)]
        rows.append(("%s attr%d" % (key, n), got.hex(), want.hex(), "=" if got == want else "DIFF"))
        off += len(want)
    return rows


def compare_session(res, frames, recs, verbose):
    """every reply of a session vs the recorded reply to the same request: (replies that differ, fields compared,
    attribute values equal, values masked); each frame gets "decoded", "cmp" (rows field/ours/recorded/verdict) and, when
    it differs, "why" (classify; None = UNEXPLAINED). Readback frames are compared with the snapshot values instead."""
    ndiff = nfixed = nattr = nmasked = 0
    state = {"me": {}, "any": None}          # classify()'s memory: the first differing write per ME, and overall
    CTX["evidence"] = log_evidence(res.get("logs", []))
    for f, fr in zip(res["frames"], frames):
        d = decode(bytes.fromhex(f["reply"])) if f["reply"] else None
        f["decoded"] = {k: (v.hex() if isinstance(v, bytes) else v) for k, v in (d or {}).items() if k != "_msg"}
        f["verdict"], f["trust"] = fr.get("verdict"), fr.get("trust")
        if fr.get("act") == 15:                 # a MIB reset: every ME starts again
            state = {"me": {}, "any": None}
        if fr.get("mibcompare") is not None:  # the whole-MIB comparison: reported in res["mibcompare"], never failed
            mc = res.setdefault("mibcompare", {"gets": 0, "values": 0, "equal": 0, "failed_gets": 0, "differ": []})
            mc["gets"] += 1
            rows = compare_readback(fr, d, "mibcompare") if d else [("mibcompare", None, "an answer", "DIFF")]
            f["cmp"], f["mibcompare"] = rows, True
            if len(rows) == 1 and not rows[0][0].startswith("mibcompare attr"):
                mc["failed_gets"] += 1
                mc["differ"].append("%d 0x%04x: %s" % (fr["cls"], fr["inst"], rows[0][:3]))
                continue
            for r in rows:
                mc["values"] += 1
                mc["equal"] += r[3] == "="
                if r[3] == "DIFF":
                    mc["differ"].append("%d 0x%04x %s: %s vs %s" % (fr["cls"], fr["inst"], r[0], r[1], r[2]))
            continue
        if fr.get("readback") is not None:
            if not d:
                f["cmp"], f["why"] = [("readback", None, "an answer", "DIFF")], "no answer"
                ndiff += 1
                continue
            rows = compare_readback(fr, d)
            f["cmp"] = rows
            f["readback"] = True
            nfixed += sum(1 for r in rows if r[3] in ("=", "DIFF"))
            nattr += sum(1 for r in rows if r[3] == "=")
            if any(r[3] == "DIFF" for r in rows):
                ndiff += 1
                key = (fr["cls"], fr["inst"])
                f["why"] = ("cascade: the write at k%d to this ME already differed" % state["me"][key]
                            if key in state["me"] else None)
                if verbose:
                    print("   DIFF k%d READBACK %d 0x%04x [%s]: %s" % (f["k"], fr["cls"], fr["inst"], f["why"] or "UNEXPLAINED",
                          "; ".join("%s ours=%s snapshot=%s" % (r[0], r[1], r[2]) for r in rows if r[3] == "DIFF")))
            continue
        rec = recorded_reply(recs, fr["rec_seq"], fr["tci"]) if recs and fr.get("rec_seq") is not None else None
        if not (d and rec):
            f["cmp"] = None
            continue
        rows = compare(fr, d, rec)
        f["cmp"] = rows
        f["rec_reply_seq"] = rec["seq"]
        nfixed += sum(1 for r in rows if r[3] in ("=", "DIFF"))
        nattr += sum(1 for r in rows if r[0].startswith("attr") and r[3] == "=")
        nmasked += sum(1 for r in rows if r[3] == "masked")
        bad = [r for r in rows if r[3] == "DIFF"]
        if bad:
            ndiff += 1
            f["why"] = classify(fr, rec, rows, state)
            if fr.get("act") in (4, 6, 8, 29):
                state["me"].setdefault((fr.get("cls"), fr.get("inst")), f["k"])
                if state["any"] is None:
                    state["any"] = f["k"]
            if verbose:
                print("   DIFF k%d rec#%d tci=0x%04x [%s] %s: %s" % (f["k"], rec["seq"], f["tci"], f["why"] or "UNEXPLAINED",
                      rec["text"][:70], "; ".join("%s ours=%s rec=%s" % (r[0], r[1], r[2]) for r in bad)))
    return ndiff, nfixed, nattr, nmasked


def diff_classes(res):
    """{why: count} over a compared session's differing frames (None -> "UNEXPLAINED")"""
    import collections
    c = collections.Counter()
    for f in res["frames"]:
        if f.get("cmp") and not f.get("mibcompare") and any(r[3] == "DIFF" for r in f["cmp"]):
            c[("readback: " if f.get("readback") else "") + (f.get("why") or "UNEXPLAINED")] += 1
    return dict(c)


# ------------------------------------------------------------------ PHASE 2: two daemons, one comparator ------------
# requests the ioctl entry serves BEFORE the function tables (oracle 0x4c1b0: type 2 = the event arms, type 1 nr 0xff and
# 0x2000c864 = the CLIs), so the ABI tables do not list them
SPECIAL_REQS = {("onu", 0x400802c8): ("FIO_ONU_EVENT_FIFO", 0), ("onu", 0x800402c9): ("FIO_ONU_EVENT_ENABLE_SET", 4),
                ("onu", 0x400402ca): ("FIO_ONU_EVENT_ENABLE_GET", 0)}
# in-payloads that are C STRINGS: the bytes after the first NUL are the caller's uninitialised buffer (phase 1: 9 bytes of
# stack after "omci_download_enable=1" in stock2's ONU_TEST_MODE_SET), masked as ".."
STRING_REQS = {("onu", 0x8020010b)}
TYPED = re.compile(r"^(\d+) (onu|optic|sfp) req=0x([0-9a-f]+) size=(\d+) len=(\d+)(?: in=([0-9a-f]*))?(.*)$")
CLI = re.compile(r"^(\d+) (onu|optic|sfp) cli verb=(\S*) text=\[(.*)\](.*)$")


def load_abi(d):
    """{(dev, req): (name, size_in)} from the ORACLE-derived ABI tables (port_scoping/oracle_751/abi_{onu,optic}_751.json,
    extracted from the 7.5.1 .ko function tables: the driver copies min(hdr.length, size_in) bytes in - oracle 0x4bf34)"""
    out = dict(SPECIAL_REQS)
    try:
        for t in json.load(open(os.path.join(d, "abi_onu_751.json"))).values():
            for e in t["entries"]:
                out[("onu", int(e["idHex"], 16))] = (e["name"] if not e["name"].startswith("(") else "nr%d" % e["nr"], e["size_in"])
        for tn, t in json.load(open(os.path.join(d, "abi_optic_751.json"))).items():
            if tn.startswith("_"):              # _meta: the extraction's provenance, not a table
                continue
            for e in t["entries"]:
                out[("optic", int(e["id_hex"], 16))] = (e["name"], e["size_in"])
    except (OSError, ValueError, KeyError) as e:
        broken("cannot load the 7.5.1 ABI tables from %s (%s): the ioctl streams cannot be normalised" % (d, e))
    return out


# THE EXPECTED-DIFFERENCE LEDGER (phase 3, 2026-10-14): every KNOWN, reasoned difference between stock2's and OUR daemon's
# driver traffic. An entry names its cause - an OMCID-FIX(...) marker in src/omcid (a stock2 bug ours deliberately does not
# copy) or the stock2 VA that makes a byte range noise - and matches NARROWLY: a device + request id + a payload condition
# + a byte range or an exact count, never a whole request. Applied ONLY to stock2 vs ours (the controls compare raw).
#   kind "fix"    a call stock2 makes and ours must NOT (side "stock2"): removed from stock2's startup stream, exactly
#                 `count` times; the entry is ASSERTED - if stock2 lacks it or ours makes it, the ledger is wrong (or the
#                 fix was reverted) and the verdict fails
#   kind "noise"  bytes [lo, hi) of the matching requests' in-payload are masked on BOTH sides (never asserted: noise
#                 may or may not differ run to run); its hits are reported
#   kind "exit-extra"  a call OURS makes as the LAST `count` call(s) of its SIGTERM teardown and stock2 never makes there
#                 (side "ours"): removed from ours's teardown; ASSERTED like a fix (stock2 0, ours exactly `count`, at the end)
#   kind "teardown-fix"  a SEQUENCE of adjacent calls (`seq`: request id + in-payload prefix each) stock2 makes in its SIGTERM
#                 teardown and ours must not (side "stock2"): removed from stock2's teardown; ASSERTED like a fix (stock2
#                 exactly `count`, ours 0) — W1029, the teardown's twin of "fix", which covers the startup stream only
#   kind "start-extra"  a call OURS makes in its startup stream and stock2 never makes there (side "ours"): removed from
#                 ours's startup stream; ASSERTED like a fix (stock2 0, ours exactly `count`) — the mirror of "fix" (W1440 XD)
# the GPE tables mod_onu 7.5.1 reads BY INDEX on FIO_GPE_TABLE_ENTRY_GET (DATA, 2026-10-14): every PE table (id 0x40..
# 0x4f: gpe_table_entry_intresp 0x32d38 -> sce_pe_table_entry_read, which takes id - 0x40 < 16, 0x31cb0) and the COP
# tables whose cop_tbl_cfg type is < 2 (cop_read, 0x30ac0); the other COP tables are searched by the entry's data
INDEXED_TABLE_IDS = frozenset([0x0b, 0x11, 0x19, 0x21, 0x23, 0x29, 0x2b] + list(range(0x40, 0x50)))
# the COP tables (id < 0x40: gpe_table_entry_intresp's `sltiu 0x40` @0x32d38), which FIO_GPE_TABLE_ENTRY_READ (command 3)
# reads BY INDEX whatever their cop_tbl_cfg type (cop_read @0x30aac, W878)
COP_TABLE_IDS = frozenset(range(0x00, 0x40))
EXPECTED = [
    {"id": "host-link-at-exit", "kind": "exit-extra", "dev": "onu", "req": 0x80040705, "in_prefix": "00000000", "count": 1,
     "cause": "OMCID-FIX(host link at exit), TASKS #620: ours switches the host link's LAN port (FIO_LAN_PORT_ENABLE, port "
              "0 here) on as the last call of its exit (since W1023 ME 11's shutdown leaves it on — host-link-kept — so the "
              "enable restores what an OLT lock or the loop detection left); stock2 never enables it at exit"},
    {"id": "host-link-kept", "kind": "teardown-fix", "dev": "onu", "count": 1,
     # (the row write is matched by its valid bit too — data word 0 bit 31 CLEAR, in-bytes 16..19 after the nil word: ours's
     #  other RMWs of row 0 in a teardown keep it set; the GET's second word / index pin row 0)
     "seq": ((0xc0540501, "000000430000000100000000"),
             (0x80540500, "000000430000003f00000000", lambda h: len(h) > 32 and h[32] in "01234567"),
             (0xc0340704, "00000000"), (0x80340703, "0000000000000000")),
     "ours_free": (0,),     # (ours reads row 0 in its teardown for the RMWs that keep it valid)
     "cause": "OMCID-FIX(host link kept) (W1023, W1035; OMCID_FIXES.md row `host link kept`): stock2's ME 11 shutdown reads the "
              "host link's GPE LAN-port row (FIO_GPE_TABLE_ENTRY_GET / SET of table 67, row 0: its valid bit cleared — lct0's rx "
              "frozen, W1042 F1), then its LAN port (FIO_LAN_PORT_CFG_GET, port 0 here) and writes it back with uni_port_en 0 "
              "(FIO_LAN_PORT_CFG_SET: the router's link goes down); ours makes none of the four calls"},
    # (`ours_free`: the sequence's calls ours MAY make elsewhere in its teardown — the LCT's meter disable is the same
    #  LAN_EXCEPTION GET / SET as the tail of the locked update, and the profile SET's first word is whatever the GET handed
    #  back (the fake driver: 0), so it is matched by its place after the GET of profile 1; ours is held to never making the
    #  WHOLE sequence and never a GET of profile 1 in its teardown)
    {"id": "lct-punt-kept", "kind": "teardown-fix", "dev": "onu", "count": 1,
     "seq": ((0xc00c054a, "00000001"), (0x800c0549, ""), (0xc0100548, "00000000"), (0x80100547, "0000000000000001")),
     "ours_free": (1, 2, 3),
     "cause": "OMCID-FIX(lct punt kept) (W1035, W1028 F1; OMCID_FIXES.md row `lct punt kept`): stock2's ME 83 shutdown ends "
              "with the locked update — FIO_GPE_EXCEPTION_PROFILE_CFG_GET / SET of profile 1 clearing the management punt bits "
              "0x10488000, then the LCT port's LAN_EXCEPTION_CFG GET / SET (lct0 unreachable until an omcid starts again); "
              "ours makes none of it (the exception meter is still disabled and deleted, as stock2's)"},
    # (the read is matched by its whole input — row 13, the precondition's FIRST row, and nothing else: rows 20 / 26, the LAN /
    #  ANI profile reads and any exception-bit write that follows a precondition that HOLDS stay undeclared and fail the clause)
    {"id": "svc-check-at-start", "kind": "start-extra", "dev": "onu", "req": 0xc0140544,
     "in_prefix": "0000000d" + "00" * 16, "count": 1,
     "cause": "W1440 TI (W1440_parts/TI.md item 1): ours arms its service-level check at the start (omcid_svc.c "
              "omcid_svc_intent_set -> check_arm SVC_ARM_START); its first tick (omcid_untag.c omcid_ut_tick -> obs_ready) READS "
              "the observer's precondition, FIO_GPE_EXCEPTION_QUEUE_CFG_GET of redirection row 13 first; the row does not copy "
              "to an exc queue (here the fake driver's zeros, on every image today queue 255, snooping 0), so the check ends "
              "unavailable and nothing is written; stock2 has no such check"},
    # (TASKS #622, 2026-10-15: the "no-download-test-mode" fix entry is gone — ours issues stock2's startup row
    # FIO_ONU_TEST_MODE_SET "omci_download_enable=1" in ME 7's default PRETEND mode; the REFUSE mode's "=0" is not run here)
    {"id": "stock2-child-tod-sync", "kind": "child", "dev": "onu", "reqs": (0x40140428, 0x80140426),
     "cause": "stock2 forks at the OLT-G Set (its `fw_printenv olt_type` popen) and the forked CHILD's records of "
              "FIO_GPE_TOD_SYNC_GET/SET are logged too (` CHILD`, same seq as the parent's - omcidev_core.h writeall); "
              "whether a real kernel sees them is open (INFERENCE: qemu-user runs vfork as fork) - stock2's CHILD-tagged "
              "copies of these two requests are dropped, never asserted"},
    {"id": "pm-poll-counter-reads", "kind": "periodic", "dev": "onu",
     "names": ("FIO_GPE_TMU_COUNTER_GET", "FIO_LAN_TOTAL_COUNTER_GET", "FIO_GPE_SCE_COUNTER_GET", "FIO_LAN_COUNTER_GET",
               "FIO_GTC_COUNTER_GET", "FIO_GPE_BRIDGE_PORT_COUNTER_GET", "FIO_GTC_STATUS_GET",
               "FIO_GPE_GEM_TOTAL_COUNTER_GET", "FIO_GPE_BRIDGE_PORT_TOTAL_COUNTER_GET"),
     "cause": "the daemons' PM threads read these counters on a TIMER (INFERENCE: they land in frames whose request has "
              "nothing to do with counters - a Create of ME 296 or 273 - and in a different frame each run), so a frame's "
              "list splits them by time: they are taken out of the PER-FRAME comparison on both sides and their run "
              "totals are reported instead (the startup stream keeps them). W1150: ours's TV document reads the multicast "
              "GEM port's totals (FIO_GPE_GEM_TOTAL_COUNTER_GET) and the LAN port's (FIO_LAN_TOTAL_COUNTER_GET) on its own "
              "60-s timer once a multicast service is compiled - read-only, nothing cleared. W1439 TP: the Service Map's "
              "multicast evidence reads a bridge port's totals the same way (FIO_GPE_BRIDGE_PORT_TOTAL_COUNTER_GET, "
              "omci_api_mac_bridge_port_total_get, ours only, never cleared by a read): one run had it in frame k355, the "
              "next in k257 and k355"},
    {"id": "me-type-table-dup", "kind": "table", "cls": 287, "inst": 0, "mask": 0x8000, "entry": 2, "dup": "009d",
     "cause": "OMCID-FIX(me type table dup): stock2's ME 287 attr 1 (ME type table) lists class 157 twice (its class "
              "table 0x44f670); ours lists it once - the Get's table size is 2 more on stock2's side and the Get next "
              "chunks shift by one entry. Ledgered only when the WHOLE tables agree after removing ONE 0x009d entry from "
              "stock2's (ASSERTED whenever the table is read differently)"},
    {"id": "table-get-data-unread", "kind": "noise", "dev": "onu", "req": 0xc0540501, "in_ids": INDEXED_TABLE_IDS,
     "mask": (12, 48),
     "cause": "word 3 (`nil`) and the data area (bytes 12..47) of a FIO_GPE_TABLE_ENTRY_GET of a table the driver reads BY "
              "INDEX are never read by it - mod_onu 7.5.1 gpe_table_entry_get 0x351c4 -> gpe_table_entry_intresp 0x32d28: "
              "a PE table (id >= 0x40) -> sce_pe_table_entry_read (0x31c78 / 0x31a88: loads words 0x0, 0x4, 0x8 only; the "
              "data is its OUTPUT), a COP table whose cop_tbl_cfg type (.rodata 0x1e77c + 24 * id, word 0, not relocated) "
              "is < 2 -> cop_read 0x4f624 (words 0x0, 0x4, 0x8 only; its `lw 0xc` @0x4f674 is cop_tbl_cfg's) - the COP "
              "tables of type 2..4 are SEARCHED by the data (cop_searchr 0x30ad4) and are NOT in this set. stock2 hands "
              "these requests its uninitialised buffer (VA 0x4440d0: table_read memsets 32 of the 84 bytes; stack "
              "addresses in the 32-byte PE 65 / COP 25 / COP 33 reads, run to run) and ours zeroes it - none reaches "
              "the driver"},
    {"id": "table-read-data-unread", "kind": "noise", "dev": "onu", "req": 0xc0540504, "in_ids": COP_TABLE_IDS,
     "mask": (12, 48),
     "cause": "word 3 (`nil`) and the data area (bytes 12..47) of a FIO_GPE_TABLE_ENTRY_READ of a COP table (id < 0x40) are "
              "never read by mod_onu 7.5.1: gpe_table_entry_read 0x35180 copies the 0x30-byte input into its entry and calls "
              "gpe_table_entry_intresp 0x32d28 with command 3; 0x309d4's `beq a1,3` @0x30aac calls cop_read 0x4f624 for EVERY "
              "cop_tbl_cfg type (the GET's command 5 searches types 2..4 by the data — table-get-data-unread is narrower), "
              "and cop_read loads the entry's words 0x0, 0x4, 0x8 only. stock2's ME 50 walk (0x43bf38: id 10, length 32 "
              "@0x43c04c) re-uses its stack entry — the stack's bytes on the first READ, the previous reply's after — and "
              "ours clears it (W878)"},
    {"id": "table-set-nil-unread", "kind": "noise", "dev": "onu", "req": 0x80540500, "in_ids": INDEXED_TABLE_IDS,
     "mask": (12, 16),
     "cause": "word 3 (`nil`, bytes 12..15) of a FIO_GPE_TABLE_ENTRY_SET of a PE table (id 0x40..0x4f) or of a COP table of "
              "cop_tbl_cfg type < 2 never reaches the hardware: mod_onu 7.5.1 gpe_table_entry_set 0x33548 -> intcmd 0x33524 "
              "-> a PE table: the PE write 0x317d4, which copies the request's words 0x0, 0x4, 0x8 and 0x10..0x4f into its "
              "own entry (0x317e4..0x31890) and never loads 0xc; a COP table: 0x33024 copies word 3 into its local entry "
              "(`lwl 0xc` @0x3309c -> sp+0x24) and, for SET of a type 0 / 1 / 4 table (the jump arm 0x331f0: mask 0x13), "
              "calls cop_write 0x4f614 -> 0x4f360, which loads the entry's words 0x0, 0x4, 0x8 and memcpys from +0x10 (or "
              "+0x30) - never +0xc (the searched types 2 / 3 go through cop_search and are NOT in this set). stock2 puts "
              "the ME id there in its bridge-port (PE 65) writes (r604 k220-k222: 0x0101 / 0x01ff / 0x2081) and stack "
              "words in COP 11 / 33 writes (anime4000 k244: 0x00001102, k260: 0x0044f210), ours 0"},
] + [
    # W1151: the index of the 65th upstream shaper — stock2 64, ours 67 — in each token-bucket shaper request that carries
    # it (word 0 of gpe_token_bucket_shaper / _cfg): masked on both sides only when it is one of the two
    {"id": "driver-shapers-kept-%s" % n, "kind": "noise", "dev": "onu", "req": r, "in_ids": frozenset([64, 67]),
     "mask": (0, 4),
     "cause": "OMCID-FIX(driver shapers kept) (W1151): stock2 maps the 65th shaper (64 upstream priority queues + the DS "
              "scheduler 67's) to index 64 — the driver's own shaper of the host netdev's path (7.5.1 gpe_shaper_create "
              "@0x29778, pool from 64) — and ours to 67, past the driver's 64-66; " + n + " of that shaper"}
    for n, r in (("create", 0x80080446), ("delete", 0x80080447), ("cfg-set", 0x801c0422))
] + [
    {"id": "pm-thr-at-create", "kind": "extra", "side": "ours", "act": 4,
     "classes": frozenset([24, 52, 89, 267, 276, 296, 312, 321, 322, 341, 343]),
     "names": frozenset(["FIO_LAN_COUNTER_THRESHOLD_GET", "FIO_LAN_COUNTER_THRESHOLD_SET", "FIO_GPE_BRIDGE_COUNTER_THRESHOLD_GET",
                         "FIO_GPE_BRIDGE_COUNTER_THRESHOLD_SET", "FIO_GPE_GEM_COUNTER_THRESHOLD_GET",
                         "FIO_GPE_GEM_COUNTER_THRESHOLD_SET", "FIO_GTC_COUNTER_THRESHOLD_GET", "FIO_GTC_COUNTER_THRESHOLD_SET"]),
     "cause": "OMCID-FIX(pm thr at create): stock2 applies a PM ME's TCA thresholds at Create only for 51 / 135 / 334 / 425 "
              "(their init runs default_me_init -> me_data_write -> pm_me_thr_set); 24 / 52 / 89 / 267 / 276 / 296 / 312 / "
              "321 / 322 / 341 / 343 get them only on a later Set of attribute 2 or a Threshold-data update, so a Create "
              "with a threshold data pointer leaves the counters unguarded. Ours applies them at Create. Matched only on a "
              "Create of those classes, when removing ours's counter-THRESHOLD calls (and nothing else) makes the two "
              "lists identical and stock2 issued none"},
    {"id": "pm-update-thr-uninit", "kind": "zero-words", "acts": frozenset([4, 8]),
     "names": frozenset(["FIO_LAN_COUNTER_THRESHOLD_SET", "FIO_GPE_BRIDGE_COUNTER_THRESHOLD_SET",
                         "FIO_GPE_GEM_COUNTER_THRESHOLD_SET", "FIO_GTC_COUNTER_THRESHOLD_SET"]),
     "cause": "OMCID-FIX(pm update thr uninit): default_me_update 0x42ab70 (the update of every PM class but 334 / 425) "
              "hands the class thr_set seven UNINITIALISED stack words when Threshold data 1 is absent (and thr[14] "
              "always: @0x42abca skips the fill) - they reach the driver (r605 k241: 0x004a50a0); ours sends 0. Matched "
              "only on a Create / Set when the two lists have the same calls in the same order and every difference is "
              "a 4-byte word of a counter-THRESHOLD SET payload that is 0 on ours's side"},
    {"id": "test-result-kept", "kind": "test-result",
     "reads": {263: ("optic FIO_MM_DDMI_ELECTRICAL_VOLTAGE_GET len=4", "optic FIO_BOSA_RX_STATUS_GET len=32",
                     "optic FIO_BOSA_TX_STATUS_GET len=24", "optic FIO_BOSA_TX_STATUS_GET len=24",
                     "optic FIO_MM_LASER_TEMPERATURE_GET len=2"), 256: ()},
     "cause": "OMCID-FIX(test result kept): stock2 keeps one Test-result thread per ME and a second Test on that ME while the "
              "first thread still sleeps (1 s) deletes it (0x410cc8-0x410cd0 ANI-G / 0x420a06-0x420a0e ONU-G), so the earlier "
              "Test never gets its Test result; ours sends it. Matched only when ours's extra Test result (MT 27) answers a "
              "Test that stock2 left unanswered AND stock2 did answer a LATER Test on the same ME; that result's own reads "
              "(ANI-G: voltage, RX, TX x2, temperature, in order; ONU-G: none) are dropped from ours's frame, nothing else"},
    {"id": "msc-lan-uninit", "kind": "failed-create-stock2", "cls": 310, "table": 0x43, "min_index": 4,
     "names": frozenset(["FIO_GPE_TABLE_ENTRY_GET", "FIO_GPE_TABLE_ENTRY_SET"]),
     "cause": "OMCID-FIX(msc lan uninit) (TASKS #651, W875): a Create of ME 310 that fails (no bridge port, a refused "
              "attribute) - stock2's init returns before it sets the ME's malloc'd LAN word (0x41f11e-0x41f1e0) and the failed "
              "init's shutdown hands that garbage to the MC ext-VLAN clears: GET / SET pairs of table 0x43 (LAN port) at an "
              "index no LAN port has (sudo's B k16: 0xa050; cli_xdiff's MSCLAN 0x6030); ours starts at no LAN port and writes "
              "nothing. Matched only on a Create of ME 310 both daemons answered with the same NON-zero result, ours issuing "
              "no call and every stock2 call a TABLE_ENTRY GET / SET of table 0x43 at an index >= 4; stock2's calls dropped"},
    {"id": "ani-g-tx-level-no-power", "kind": "reply", "cls": 263, "attr": 14, "a": "0000", "b": "8000",
     "cause": "OMCID-FIX(tx level no power): ANI-G attr 14 (Transmit optical level) when the BOSA reports no TX power "
              "(the fake driver's FIO_BOSA_TX_STATUS_GET answers 0): stock2 encodes log10(0) as 0x0000 (0 dBm), ours "
              "answers 0x8000 - the reply bytes of attr 14 only, stock2 0x0000 vs ours 0x8000 exactly"},
]


TIMER_SETTLE = 1.3   # seconds: past the 1000-ms timers (Test result, the 309 / 65531 / 65282 refresh) with qemu's slack


def timer_frame(frame):
    """does this request arm a 1-s daemon timer (a Test; a Create / Set of ME 309 / 65531 / ZTE 65282 — 65282's update
    0x4286a0 arms a 1000-ms timer whose handler 0x4285ec refreshes every ME 310)?"""
    if len(frame) < 8:
        return False
    act, cls = frame[2] & 0x1f, int.from_bytes(frame[4:6], "big")
    return act == 18 or (act in (4, 8) and cls in (309, 65531, 65282))


def set_action_timeout(root, ms):
    """`ats <ms>` through the daemon's command line (cli_xdiff's client: stock2's lib_cli pipe /tmp/pipe/omci_0_*, or — W914,
    omcid's ONE transport — OUR omcid's ubus method `cli`, whichever this daemon serves); the reply, or None"""
    if not ms:
        return None
    sys.path.insert(0, os.path.join(HERE, "..", "..", "src", "omcid", "test"))
    import cli_xdiff
    via = cli_xdiff.transport_of(root.R, 20)
    if via is None:
        return None
    rep = cli_xdiff.transact(root.R, b"ats %d\n" % ms, first_ms=5000, total_ms=20000, via=via)
    return rep.decode("latin-1") if rep is not None else None


def cli_due(a, seq, next_seq):
    """the --cli entries due after a frame of recording seq SEQ: SEQ <= their seq < the next frame's (all the rest after
    the last frame)"""
    out = []
    for spec in getattr(a, "cli", None) or []:
        cs, _, cmd = spec.partition(":")
        cs = int(cs, 0)
        if seq is not None and cs >= seq and (next_seq is None or cs < next_seq):
            out.append((cs, cmd.strip()))
    return out


def cli_send(root, cmd, quiet):
    """one command through omcid's command line (the FIFO, or OUR `cli` method since W914), then wait for the driver traffic to
    go quiet (as after a frame)"""
    sys.path.insert(0, os.path.join(HERE, "..", "..", "src", "omcid", "test"))
    import cli_xdiff
    rep = cli_xdiff.transact(root.R, cmd.encode() + b"\n", first_ms=5000, total_ms=20000,
                             via=cli_xdiff.transport_of(root.R, 20) or "fifo")
    lp = root.p("out/ioctl.log")
    last, t_last, t0 = -1, time.time(), time.time()
    while time.time() - t_last < max(quiet, 0.3) and time.time() - t0 < 5.0:
        n = os.path.getsize(lp) if os.path.exists(lp) else 0
        if n != last:
            last, t_last = n, time.time()
        time.sleep(0.02)
    return rep.decode("latin-1") if rep is not None else None


def ledger_new():
    return {"hits": {e["id"]: 0 for e in EXPECTED}, "fix": {}}


CALL_KEY = re.compile(r"^(\S+ (\S+) len=\d+) in=([0-9a-f.~]*)(.*)$")   # norm_line's typed key: (dev name len) in=HEX rest


def extra_words_equal(e, ka, rest):
    """an "extra" entry's optional `words` ({request name: byte offsets}): ka and rest are the same calls in the same order,
    and every difference is a 4-byte word of a call so named, at one of its offsets, that is 0 on stock2's side (ka) ->
    the set of first in-words (the request's key: a GEM port id) of the calls that differ; None when they do not match"""
    w = e.get("words")
    if not w or len(ka) != len(rest):
        return None
    ids = set()
    for x, y in zip(ka, rest):
        if x == y:
            continue
        mx, my = CALL_KEY.match(x), CALL_KEY.match(y)
        if not mx or not my or mx.group(1) != my.group(1) or mx.group(4) != my.group(4) or mx.group(2) not in w or \
                len(mx.group(3)) != len(my.group(3)) or not re.fullmatch(r"[0-9a-f]{8,}", mx.group(3)[:8]):
            return None
        hx, hy = mx.group(3), my.group(3)
        for o in range(0, len(hx), 8):
            if hx[o:o + 8] != hy[o:o + 8] and (o // 2 not in w[mx.group(2)] or hx[o:o + 8] != "00000000"):
                return None
        ids.add(int(hx[:8], 16))
    return ids


def ledger_extra(frame, ka, kb, ledger):
    """the "extra" entries (frame level): for a request of the entry's action on one of its classes, ours's calls named in
    the entry are dropped from kb - only when stock2 issued none of them and what is left equals ka exactly (or, for an
    entry with `words`, differs from it only in those words, stock2's 0: extra_words_equal); else kb is returned unchanged
    (the frame stays a difference, in full)"""
    if not ledger or ka == kb or len(frame) < 8:
        return kb
    act, cls = frame[2] & 0x1f, int.from_bytes(frame[4:6], "big")
    for e in EXPECTED:
        if e["kind"] != "extra" or e["act"] != act or cls not in e["classes"]:
            continue
        if e.get("mask_any") and not (len(frame) >= 10 and int.from_bytes(frame[8:10], "big") & e["mask_any"]):
            continue                    # (TASKS #629) only a request naming one of these attributes (baseline mask @8)
        named = lambda k: len(k.split()) > 1 and k.split()[1] in e["names"]
        if any(named(k) for k in ka):
            continue
        rest = [k for k in kb if not named(k)]
        ids = set() if rest == ka else extra_words_equal(e, ka, rest)
        if len(rest) < len(kb) and ids is not None:
            ledger["hits"][e["id"]] += 1
            ledger.setdefault("kept_words", {}).setdefault(e["id"], set()).update(ids)
            return list(ka)
    for e in EXPECTED:
        if e["kind"] != "zero-words" or act not in e["acts"] or len(ka) != len(kb):
            continue
        ok, hit = True, False
        for x, y in zip(ka, kb):
            if x == y:
                continue
            px, py = x.split(" in="), y.split(" in=")
            if len(px) != 2 or len(py) != 2 or px[0] != py[0] or px[0].split()[1] not in e["names"] or \
                    len(px[1]) != len(py[1]) or len(px[1]) % 8:
                ok = False
                break
            for w in range(0, len(px[1]), 8):
                if px[1][w:w + 8] != py[1][w:w + 8] and py[1][w:w + 8] != "00000000":
                    ok = False
            hit = True
        if ok and hit:
            ledger["hits"][e["id"]] += 1
            return list(ka)
    return kb


def ledger_failed_create(frame, rep_a, rep_b, ka, kb, ledger):
    """the "failed-create-stock2" entries (frame level, TASKS #651): stock2's (side a's) calls dropped from ka for a Create of
    the entry's class that BOTH daemons refused with the same non-zero result, when ours (kb) issued none and every stock2
    call is a TABLE_ENTRY GET / SET of the entry's table at an index >= min_index; else ka unchanged (the frame stays a
    difference, in full)"""
    if not ledger or ka == kb or kb or len(frame) < 8 or not rep_a or rep_a != rep_b or len(rep_a) < 18:
        return ka
    act, cls = frame[2] & 0x1f, int.from_bytes(frame[4:6], "big")
    if act != 4 or rep_a[16:18] == "00":
        return ka
    for e in EXPECTED:
        if e["kind"] != "failed-create-stock2" or e["cls"] != cls:
            continue
        ok = bool(ka)
        for k in ka:
            w = k.split()
            m = re.search(r"\bin=([0-9a-f~]{24})", k)
            if len(w) < 2 or w[0] != "onu" or w[1] not in e["names"] or not m or "~" in m.group(1)[:24] or \
                    int(m.group(1)[0:8], 16) != e["table"] or int(m.group(1)[16:24], 16) < e["min_index"]:
                ok = False
                break
        if ok:
            ledger["hits"][e["id"]] += len(ka)
            # the rows those SETs left in the driver model (the state comparison drops them from stock2's side, see xdiff)
            for k in ka:
                if k.split()[1].endswith("_SET"):
                    m = re.search(r"\bin=([0-9a-f]{24})", k)
                    ledger.setdefault("stock2_rows", set()).add((int(m.group(1)[0:8], 16), int(m.group(1)[16:24], 16)))
            return []
    return ka


def ledger_state(sa, sb, ledger, key=None):
    """TASKS #651 (W875): a row of the driver model stock2 (side a) alone holds because a ledgered failed-create SET wrote it
    (msc-lan-uninit's garbage-index LAN-port clear: `tbl 0x43 41040 0 0 0 0 0 0 0 0` on sudo's B) — dropped from stock2's
    model lines only when its (table, index) is one those SETs wrote, the row is all zero and ours has no row there.
    W1035 (W1042 F1), the state AFTER the shutdown: when host-link-kept occurred in the teardown, the host link's GPE LAN-port
    row (table 0x43, row 0) is VALID in ours (word 0 bit 31) where stock2's teardown cleared it — stock2's line is taken as ours
    when the two differ by that bit alone (hit `host-link-kept-state`); any other difference of the row still differs"""
    if key == "state_close" and ((ledger or {}).get("fix", {}).get("host-link-kept") or {}).get("occurred"):
        out = []
        for l in sa:
            w = l.split()
            m = next((x for x in sb if x.split()[:3] == ["tbl", "0x43", "0"]), None) if w[:3] == ["tbl", "0x43", "0"] else None
            if m and len(m.split()) == len(w) and m.split()[4:] == w[4:] and re.fullmatch(r"[0-9a-f]+", w[3]) and \
                    re.fullmatch(r"[0-9a-f]+", m.split()[3]) and int(m.split()[3], 16) == (int(w[3], 16) | 0x80000000) and \
                    m != l:
                ledger["hits"]["host-link-kept-state"] = ledger["hits"].get("host-link-kept-state", 0) + 1
                l = m
            out.append(l)
        sa = out
    kept = ((ledger or {}).get("kept_words") or {}).get("268-set-keeps-port-state") or set()
    if kept:
        # 268-set-keeps-port-state's driver state: a GEM port whose ledgered SET differed in is_omci / is_mc /
        # encryption_enable (stock2's 0) holds those values in ours's model — stock2's line is taken as ours when the two
        # differ in omci= / mc= / enc= alone, stock2's 0
        out = []
        for l in sa:
            w = l.split()
            if len(w) >= 2 and w[0] == "gem" and w[1].isdigit() and int(w[1]) in kept:
                m = next((x for x in sb if x.split()[:2] == w[:2]), None)
                mw = m.split() if m else []
                if m and m != l and len(mw) == len(w) and all(
                        a == b or (a.split("=")[0] in ("omci", "mc", "enc") and a.split("=")[0] == b.split("=")[0] and
                                   a.endswith("=0")) for a, b in zip(w, mw)):
                    ledger["hits"]["268-set-keeps-port-state"] += 1
                    l = m
            out.append(l)
        sa = out
    rows = (ledger or {}).get("stock2_rows") or set()
    if not rows:
        return sa
    keep = []
    for l in sa:
        w = l.split()
        if len(w) >= 3 and w[0] == "tbl" and re.fullmatch(r"0x[0-9a-f]+", w[1]) and w[2].isdigit() and \
                (int(w[1], 16), int(w[2])) in rows and all(x == "0" for x in w[3:]) and \
                not any(m.split()[:3] == w[:3] for m in sb):
            ledger["hits"]["msc-lan-uninit"] += 1
            continue
        keep.append(l)
    return keep


def ledger_mask(dev, req, inb, ledger):
    """the noise entries applied to one call's (cut) in-payload hex; inb unchanged when none matches"""
    if not ledger or inb is None:
        return inb
    for e in EXPECTED:
        if e["kind"] != "noise" or e["dev"] != dev or e["req"] != req:
            continue
        off, val = e.get("in_eq", (0, ""))
        if inb[2 * off:2 * off + len(val)] != val or ("len" in e and len(inb) != 2 * e["len"]):
            continue
        if "in_ids" in e and (len(inb) < 8 or int(inb[:8], 16) not in e["in_ids"]):
            continue
        lo, hi = e["mask"]
        if len(inb) > 2 * lo:
            inb = inb[:2 * lo] + "~~" * ((min(len(inb), 2 * hi) - 2 * lo) // 2) + inb[2 * hi:]
            ledger["hits"][e["id"]] += 1
    return inb


def ledger_fix(la, lb, ledger):
    """the "fix" entries over two startup line lists (a = stock2, b = ours): stock2's matching calls removed (up to count);
    each entry's outcome recorded in ledger["fix"]: occurred = stock2 made it exactly `count` times and ours never"""
    def match(e, l):
        m = TYPED.match(l)
        return bool(m) and m.group(2) == e["dev"] and int(m.group(3), 16) == e["req"] and \
            (m.group(6) or "").startswith(e["in_prefix"])
    for e in EXPECTED:
        if e["kind"] != "fix":
            continue
        hit_a = [i for i, l in enumerate(la) if match(e, l)]
        hit_b = [l for l in lb if match(e, l)]
        drop = set(hit_a[:e["count"]])
        la = [l for i, l in enumerate(la) if i not in drop]
        ok = len(hit_a) == e["count"] and not hit_b
        ledger["fix"][e["id"]] = {"stock2": len(hit_a), "ours": len(hit_b), "expected": e["count"], "occurred": ok}
        ledger["hits"][e["id"]] = len(drop)
    return la, lb


def ledger_start_extra(la, lb, ledger):
    """the "start-extra" entries over two startup line lists (a = stock2, b = ours): ours's matching calls removed when it made
    exactly `count` of them and stock2 none (occurred); otherwise ours's list is left whole, so the extra call still differs"""
    def match(e, l):
        m = TYPED.match(l)
        return bool(m) and m.group(2) == e["dev"] and int(m.group(3), 16) == e["req"] and \
            (m.group(6) or "").startswith(e["in_prefix"])
    for e in EXPECTED:
        if e["kind"] != "start-extra":
            continue
        hit_a = [l for l in la if match(e, l)]
        idx_b = [i for i, l in enumerate(lb) if match(e, l)]
        ok = len(idx_b) == e["count"] and not hit_a
        if ok:
            drop = set(idx_b)
            lb = [l for i, l in enumerate(lb) if i not in drop]
        ledger["fix"][e["id"]] = {"stock2": len(hit_a), "ours": len(idx_b), "expected": e["count"], "occurred": ok}
        ledger["hits"][e["id"]] = e["count"] if ok else 0
    return lb


def ledger_exit_extra(la, lb, ledger):
    """the "exit-extra" entries over two teardown line lists (a = stock2, b = ours): ours's matching calls removed when they
    are its LAST calls; occurred = ours made exactly `count` of them, all at the end, and stock2 none"""
    def match(e, l):
        m = TYPED.match(l)
        return bool(m) and m.group(2) == e["dev"] and int(m.group(3), 16) == e["req"] and \
            (m.group(6) or "").startswith(e["in_prefix"])
    for e in EXPECTED:
        if e["kind"] != "exit-extra":
            continue
        hit_a = [l for l in la if match(e, l)]
        idx_b = [i for i, l in enumerate(lb) if match(e, l)]
        at_end = idx_b == list(range(len(lb) - len(idx_b), len(lb)))
        ok = len(idx_b) == e["count"] and at_end and not hit_a
        if ok:
            lb = lb[:len(lb) - e["count"]]
        ledger["fix"][e["id"]] = {"stock2": len(hit_a), "ours": len(idx_b), "expected": e["count"], "occurred": ok}
        ledger["hits"][e["id"]] = e["count"] if ok else 0
    return lb


def _td_match(dev, req, prefix, l, pred=None):
    m = TYPED.match(l)
    return bool(m) and m.group(2) == dev and int(m.group(3), 16) == req and (m.group(6) or "").startswith(prefix) and \
        (pred is None or pred(m.group(6) or ""))


def ledger_teardown_fix(la, lb, ledger):
    """the "teardown-fix" entries over two RAW teardown line lists (a = stock2, b = ours): each occurrence of the entry's
    sequence (its calls ADJACENT in stock2's teardown) removed from stock2's list when stock2 makes it exactly `count` times
    and ours never (neither the sequence nor any of its calls); returns stock2's list. Not occurred = the list unchanged.
    A run in which NEITHER side makes any of it (a template without a PPTP UNI on the host link's port: no ME 11 there to
    tear down) records nothing — the entry is not asserted there; the teardown lists are compared as they are."""
    for e in EXPECTED:
        if e["kind"] != "teardown-fix":
            continue
        k = len(e["seq"])
        free = set(e.get("ours_free", ()))
        own = [x for j, x in enumerate(e["seq"]) if j not in free]

        def seq_at(lines):
            return [i for i in range(len(lines) - k + 1)
                    if all(_td_match(e["dev"], x[0], x[1], lines[i + j], *x[2:]) for j, x in enumerate(e["seq"]))]
        at = seq_at(la)
        # ours: any call of the sequence that is its own (not ours_free), and every whole occurrence of it
        ours = sum(1 for l in lb for x in own if _td_match(e["dev"], x[0], x[1], l, *x[2:])) + (len(seq_at(lb)) if free else 0)
        if not at and not ours and not any(_td_match(e["dev"], x[0], x[1], l, *x[2:]) for l in la for x in own):
            continue                                         # not in this run (see above)
        ok = len(at) == e["count"] and ours == 0
        if ok:
            drop = {i + j for i in at for j in range(k)}
            la = [l for i, l in enumerate(la) if i not in drop]
        ledger["fix"][e["id"]] = {"stock2": len(at), "ours": ours, "expected": e["count"], "occurred": ok}
        ledger["hits"][e["id"]] = e["count"] if ok else 0
    return la


def teardown_ledger_selftest():
    """W1029: the teardown ledger's own controls, synthetic lines (no daemon): the declared host-link-kept pair (and, W1035, the
    lct-punt-kept sequence) is dropped from stock2's side and nothing else — an UNDECLARED teardown difference still makes the
    two lists differ (W1440 XD: and the start-up's svc-check-at-start, the same rule on ours's side). Returns (the wrong cases,
    the number of cases)."""
    def L(seq, req, inp):
        return "%d onu req=0x%08x size=52 len=52 in=%s" % (seq, req, inp)
    # (W1035: the host link's block is four calls — its GPE row's valid RMW (table 67, row 0), then the port-0 pair; `get0` /
    #  `set0` below carry the row's two in front of the pair, so every W1029 case reads the whole block)
    tg0, ts0 = L(0, 0xc0540501, "000000430000000100000000" + "00" * 36), L(0, 0x80540500, "000000430000003f00000000" + "00" * 36)
    ts0_valid = L(0, 0x80540500, "000000430000003f00000000" + "deadbeef" + "80000000" + "00" * 28)   # an RMW keeping row 0 valid
    get0, set0 = L(1, 0xc0340704, "00000000" + "00" * 48), L(2, 0x80340703, "00000000" + "00000000" + "ffffffff" + "00" * 40)
    set0_on = L(2, 0x80340703, "00000000" + "00000001" + "ffffffff" + "00" * 40)
    get1, set1 = L(1, 0xc0340704, "00000001" + "00" * 48), L(2, 0x80340703, "00000001" + "00000000" + "ffffffff" + "00" * 40)
    a_, b_, c_ = L(0, 0x80340001, "aa"), L(3, 0x80340002, "bb"), L(4, 0x80340009, "cc")
    H = [tg0, ts0, get0, set0]   # the host link's block, stock2's
    cases = [  # (stock2, ours, occurred, equal after the ledger, what)
        ([a_] + H + [b_], [a_, b_], True, True, "the declared block: stock2 invalidates row 0 and clears port 0, ours does not"),
        ([a_] + H + [b_, c_], [a_, b_], True, False, "an UNDECLARED teardown call besides the block still differs"),
        ([a_] + H + [b_], [a_, b_, c_], True, False, "an undeclared call on ours's side still differs"),
        ([a_] + H + [b_], [a_] + H + [b_], False, True, "ours clears port 0 too (the fix lost): ABSENT"),
        ([a_] + H + [b_], [a_, set0, b_], False, False, "ours makes part of the block: ABSENT"),
        ([a_] + H + [b_], [a_, tg0, ts0, b_], False, False,
         "W1035: ours still invalidates the host link's row (W1023's half only): ABSENT"),
        ([a_, b_], [a_, b_], None, True, "neither side makes the block (no ME 11 on the host link): not asserted"),
        ([a_, get0, set0, b_], [a_, b_], False, False, "stock2 makes the pair without the row clear: ABSENT, the lists differ"),
        ([a_, tg0, ts0, get0, b_], [a_, b_], False, False, "stock2 makes part of the block: ABSENT, and the lists differ"),
        ([a_, get1, set1, b_], [a_, b_], None, False, "the pair on port 1 is not the host link's: not dropped, the lists differ"),
        ([a_, tg0, ts0, get0, set0_on, b_], [a_, b_], False, False, "a write that leaves uni_port_en 1 is not the clear"),
        ([a_, tg0, ts0, get0, b_, set0], [a_, b_], False, False, "the calls not adjacent"),
        (H + [a_] + H + [b_], [a_, b_], False, False, "the block twice (count 1)"),
        ([a_] + H + [tg0, ts0_valid, b_], [a_, tg0, ts0_valid, b_], True, True,
         "W1035: another RMW of row 0 that keeps it valid, on both sides, is not the block"),
    ]
    bad = []
    for sa, sb, occ, eq, what in cases:
        led = ledger_new()
        out = ledger_teardown_fix(list(sa), list(sb), led)
        got = led["fix"]["host-link-kept"]["occurred"] if "host-link-kept" in led["fix"] else None
        if got != occ or (out == sb) != eq:
            bad.append("%s: occurred %s (want %s), equal %s (want %s)" % (what, got, occ, out == sb, eq))
    # W1035: lct-punt-kept — stock2's locked update after the meter (profile 1 GET / SET, the LAN port's GET / SET); the meter
    # disable before it is the same LAN GET / SET and stays on both sides
    pg, ps = L(10, 0xc00c054a, "00000001" + "00" * 8), L(11, 0x800c0549, "00000000" + "00000000" + "00000000")
    lg, ls_ = L(12, 0xc0100548, "00000000" + "00" * 12), L(13, 0x80100547, "00000000" + "00000001" + "00000009" + "00000000")
    md = L(9, 0x80040411, "00000009")
    pg2 = L(10, 0xc00c054a, "00000002" + "00" * 8)
    lcases = [
        ([a_, lg, ls_, md, pg, ps, lg, ls_, b_], [a_, lg, ls_, md, b_], True, True,
         "lct: the declared locked update after the meter: stock2 clears profile 1, ours not"),
        ([a_, lg, ls_, md, pg, ps, lg, ls_, b_], [a_, lg, ls_, md, pg, ps, lg, ls_, b_], False, True,
         "lct: ours clears profile 1 too (the fix lost): ABSENT"),
        ([a_, lg, ls_, md, pg, ps, lg, ls_, b_], [a_, lg, ls_, md, pg, ps, b_], False, False,
         "lct: ours makes the profile pair alone: ABSENT"),
        ([a_, lg, ls_, md, pg, ps, lg, ls_, b_], [a_, lg, ls_, md, pg, b_], False, False,
         "lct: ours reads profile 1 in its teardown: ABSENT"),
        ([a_, lg, ls_, md, pg, ps, lg, ls_, b_, c_], [a_, lg, ls_, md, b_], True, False,
         "lct: an UNDECLARED teardown call besides it still differs"),
        ([a_, lg, ls_, md, pg, ps, lg, ls_, b_], [a_, md, b_], True, False,
         "lct: ours without the meter disable (stock2's, not this fix) still differs"),
        ([a_, lg, ls_, md, pg2, ps, lg, ls_, b_], [a_, lg, ls_, md, b_], None, False,
         "lct: a GET of profile 2 is not the LCT's: not this entry, the lists differ"),
        ([a_, pg, ps, lg, ls_, pg, ps, lg, ls_, b_], [a_, b_], False, False, "lct: the sequence twice (count 1)"),
        ([a_, lg, ls_, md, b_], [a_, lg, ls_, md, b_], None, True, "lct: neither side makes it (no LCT): not asserted"),
    ]
    for sa, sb, occ, eq, what in lcases:
        led = ledger_new()
        out = ledger_teardown_fix(list(sa), list(sb), led)
        got = led["fix"]["lct-punt-kept"]["occurred"] if "lct-punt-kept" in led["fix"] else None
        if got != occ or (out == sb) != eq:
            bad.append("%s: occurred %s (want %s), equal %s (want %s)" % (what, got, occ, out == sb, eq))
    # W1035 (W1042 F1): the driver state after the shutdown — the host link's row 0 valid in ours, cleared in stock2's
    r0s, r0o = "tbl 0x43 0 0 0 0 0 0 0 0 0", "tbl 0x43 0 80000000 0 0 0 0 0 0 0"
    scases = [  # (host-link-kept occurred, stock2 rows, ours rows, equal after the rule, what)
        (True, [r0s], [r0o], True, "state: row 0 differs by its valid bit alone after host-link-kept"),
        (False, [r0s], [r0o], False, "state: the same rows without host-link-kept in the teardown still differ"),
        (True, [r0s], ["tbl 0x43 0 80000000 0 0 0 0 0 0 1"], False, "state: another word of row 0 differs too"),
        (True, ["tbl 0x43 1 0 0 0 0 0 0 0 0 0"], ["tbl 0x43 1 80000000 0 0 0 0 0 0 0"], False, "state: row 1 is not the host link's"),
    ]
    for occ, sa, sb, eq, what in scases:
        led = ledger_new()
        if occ:
            led["fix"]["host-link-kept"] = {"occurred": True}
        out = ledger_state(list(sa), list(sb), led, "state_close")
        if (out == sb) != eq:
            bad.append("%s: equal %s (want %s)" % (what, out == sb, eq))
    # 268-set-keeps-port-state (TASKS #858): the frame rule (a Set of 268: ours's extra GET + the SET's words) and the state rule
    sk = lambda ds: "onu FIO_GPE_GEM_PORT_SET len=28 in=00000fff00000001000000%s000000%s000000020000000000000000" % ds
    gk = "onu FIO_GPE_GEM_PORT_GET len=4 in=00000fff"
    st = lambda mc, d="2": "gem 4095 gpix=1 omci=0 mc=%s dir=%s enc=0" % (mc, d)
    set268 = bytes([0x80, 0x09, 0x48, 0x0a, 0x01, 0x0c, 0x0f, 0xff, 0x02, 0x00]) + bytes(38)
    fcases = [  # (frame, stock2 calls, ours calls, equal after the rule, the state's GEM ids recorded, what)
        (set268, [sk(("00", "00"))], [gk, sk(("00", "01"))], True, {4095}, "frame: a 268 Set, is_mc 1 on ours's side"),
        (set268, [sk(("00", "00"))], [gk, sk(("00", "00"))], True, set(), "frame: a 268 Set, the SET's bytes equal"),
        (set268, [sk(("00", "01"))], [gk, sk(("00", "00"))], False, None, "frame: stock2's word nonzero still differs"),
        (set268, [sk(("00", "00"))], [sk(("00", "01"))], False, None, "frame: no extra GET -> not this entry"),
        (set268[:5] + bytes([0x07]) + set268[6:], [sk(("00", "00"))], [gk, sk(("00", "01"))], False, None,
         "frame: the same calls on a Set of another class still differ"),
        (set268, [sk(("00", "00")).replace("00000002", "00000003")], [gk, sk(("00", "01"))], False, None,
         "frame: another word (direction) differing still differs"),
    ]
    for fr, ka, kb, eq, ids, what in fcases:
        led = ledger_new()
        out = ledger_extra(fr, list(ka), list(kb), led)
        got = (led.get("kept_words") or {}).get("268-set-keeps-port-state")
        if (out == ka) != eq or (eq and got != ids):
            bad.append("%s: equal %s (want %s), ids %s (want %s)" % (what, out == ka, eq, got, ids))
    kcases = [  # (GEM ids recorded, stock2 lines, ours lines, equal after the rule, what)
        ({4095}, [st(0)], [st(1)], True, "state: the recorded port differs in mc alone"),
        (set(), [st(0)], [st(1)], False, "state: no recorded port -> still differs"),
        ({4095}, [st(1)], [st(0)], False, "state: stock2's mc 1, ours 0 -> still differs"),
        ({4095}, [st(0)], [st(1, "3")], False, "state: the direction differs too -> still differs"),
    ]
    for ids, sa, sb, eq, what in kcases:
        led = ledger_new()
        if ids:
            led["kept_words"] = {"268-set-keeps-port-state": set(ids)}
        out = ledger_state(list(sa), list(sb), led, "state_pop")
        if (out == sb) != eq:
            bad.append("%s: equal %s (want %s)" % (what, out == sb, eq))
    # tpid-unset (W1439 part TP, OMCID-FIX(tpid unset)): the frame rule over an ext-VLAN SET's word 0 and the parser's TPID 3
    ev = lambda w0, w1="80000000": "onu FIO_GPE_EXT_VLAN_SET len=1042 in=0000000000000040%s%s" % (w0, w1) + "00" * 32
    pc = lambda t3: "onu FIO_GPE_PARSER_CFG_SET len=20 in=81000000" + "00000000" * 2 + t3 + "00000000"
    gt = lambda w0: "onu FIO_GPE_EXT_VLAN_GET len=1044 in=0000000000000040%s80000000" % w0
    hcases = [  # (stock2 calls, ours calls, equal after the rule, what)
        ([ev("00000000"), pc("00000000")], [ev("81008100"), pc("00008100")], True,
         "halves: both TPIDs and the parser slot 0 on stock2's side, 0x8100 on ours"),
        ([ev("000088a8")], [ev("810088a8")], True, "halves: the unset output TPID alone, the Set input equal"),
        ([ev("000088a8")], [ev("00008100")], False, "halves: stock2's 0x88a8 against ours's 0x8100 still differs"),
        ([ev("81008100")], [ev("00000000")], False, "halves: the sides swapped still differ"),
        ([ev("00000000", "80000000")], [ev("81008100", "80000001")], False, "halves: another word (the DSCP pointer) differing"),
        ([pc("00000000")], [pc("81000000")], False, "halves: the parser word's other half differing"),
        ([gt("00000000")], [gt("81008100")], False, "halves: the same bytes of another request still differ"),
        ([ev("00000000")], [ev("81008100"), pc("00008100")], False, "halves: a call more on ours still differs"),
    ]
    for ka, kb, eq, what in hcases:
        led = ledger_new()
        out = ledger_halves(list(ka), list(kb), led)
        if (out == ka) != eq or (led["hits"]["tpid-unset"] == 1) != eq:
            bad.append("%s: equal %s (want %s)" % (what, out == ka, eq))
    # svc-check-at-start (W1440 XD): ours's ONE precondition read of row 13 at the start is dropped from ours's startup and
    # nothing else — another row, a second read, the exception write a holding precondition would bring still differ
    def Q(seq, row):
        return "%d onu req=0xc0140544 size=20 len=20 in=%08x%s" % (seq, row, "00" * 16)
    q13, q20 = Q(5, 13), Q(6, 20)
    xw = "7 onu req=0x800c0549 size=12 len=12 in=000000010010000000000000"   # an exception-profile SET
    ecases = [  # (stock2, ours, occurred, equal after the ledger, what)
        ([a_, b_], [a_, q13, b_], True, True, "start: the declared read of row 13 on ours's side alone"),
        ([a_, b_], [a_, b_], False, True, "start: ours no longer reads it (the start arm lost): ABSENT"),
        ([a_, q13, b_], [a_, q13, b_], False, True, "start: stock2 makes it too: ABSENT"),
        ([a_, b_], [a_, q13, q13, b_], False, False, "start: the read twice (count 1): ABSENT, the lists differ"),
        ([a_, b_], [a_, q20, b_], False, False, "start: a read of row 20 alone is not the entry: the lists differ"),
        ([a_, b_], [a_, q13, q20, b_], True, False, "start: row 13 and then row 20 (the precondition read on): still differs"),
        ([a_, b_], [a_, q13, xw, b_], True, False, "start: the read and an exception write after it: still differs"),
        ([a_, b_], [a_, Q(5, 13)[:-2] + "01", b_], False, False, "start: row 13 with other input bytes is not the entry"),
    ]
    for sa, sb, occ, eq, what in ecases:
        led = ledger_new()
        out = ledger_start_extra(list(sa), list(sb), led)
        got = led["fix"]["svc-check-at-start"]["occurred"]
        if got != occ or (out == sa) != eq:
            bad.append("%s: occurred %s (want %s), equal %s (want %s)" % (what, got, occ, out == sa, eq))
    return bad, len(cases) + len(lcases) + len(scases) + len(fcases) + len(kcases) + len(hcases) + len(ecases)


def ledger_child(lines, ledger):
    """the "child" entries: stock2's CHILD-tagged records of the listed requests removed (side a only)"""
    if not ledger:
        return lines
    out = []
    for l in lines:
        m = TYPED.match(l)
        e = next((e for e in EXPECTED if e["kind"] == "child" and m and m.group(2) == e["dev"] and
                  int(m.group(3), 16) in e["reqs"] and l.rstrip().endswith(" CHILD")), None)
        if e:
            ledger["hits"][e["id"]] += 1
            continue
        out.append(l)
    return out


def ledger_periodic(keys, ledger, side):
    """the "periodic" entries over one frame's normalised keys: the timer-driven reads removed, counted per side"""
    if not ledger:
        return keys
    out = []
    for k in keys:
        e = next((e for e in EXPECTED if e["kind"] == "periodic" and k.split()[0] == e["dev"] and
                  k.split()[1] in e["names"]), None)
        if e:
            ledger["hits"][e["id"]] += 1
            ledger.setdefault("periodic_totals", {}).setdefault(side, {}).setdefault(k.split()[1], 0)
            ledger["periodic_totals"][side][k.split()[1]] += 1
            continue
        out.append(k)
    return out


def ledger_test_results(frames, fa, fb, ledger):
    """the "test-result" entry: {k: [blocks]} - the normalised keys to drop for every Test result (MT 27) ours sent that
    stock2 never sent, for a Test request stock2 left unanswered while it DID answer a later Test on the same ME (the thread
    restart); k = the frame the result's SEND is attributed to (upstream messages go by reply). Its reads may sit in the
    frame BEFORE it (ioctls go by pop: the timer can fire between frame k-1's reply and frame k's pop) - drop_pending()
    consumes each block once, in frame k-1 or k. Hits counted in ledger["hits"]."""
    e = next((x for x in EXPECTED if x["kind"] == "test-result"), None)
    if not e or not ledger:
        return {}

    def results(fx):
        out = {}
        for k, f in fx.items():
            for t in f.get("other_tx") or []:
                b = bytes.fromhex(t)
                if len(b) >= 8 and (b[2] & 0x1f) == 27:
                    out[(int.from_bytes(b[0:2], "big"), int.from_bytes(b[4:6], "big"), int.from_bytes(b[6:8], "big"))] = k
        return out
    ra, rb = results(fa), results(fb)
    tests = []                                   # (k, tci, cls, inst) of every fed Test request
    for k, fr in enumerate(frames):
        b = fr["frame"]
        if len(b) >= 8 and (b[2] & 0x1f) == 18:
            tests.append((k, int.from_bytes(b[0:2], "big"), int.from_bytes(b[4:6], "big"), int.from_bytes(b[6:8], "big")))
    drop = {}
    for key, kb in rb.items():
        tci, cls, inst = key
        if key in ra or cls not in e["reads"]:
            continue
        t0 = next((t for t in tests if t[1:] == key or (t[1] == tci and t[2] == cls)), None)
        if not t0:
            continue
        later = [t for t in tests if t[0] > t0[0] and t[2] == cls and (t[3] == inst or cls == 256)]
        if not any((t[1], t[2], 0 if cls == 256 else t[3]) in ra for t in later):
            continue
        drop.setdefault(kb, []).append(list(e["reads"][cls]))
        ledger["hits"][e["id"]] += 1
    return drop


def drop_pending(k, keys, pending):
    """apply the test-result blocks aimed at frame k (or k + 1: the reads before their send's frame) to frame k's keys, each
    block once; pending = [[target k, block, used]]"""
    for p in pending:
        if not p[2] and p[0] in (k, k + 1):
            out = drop_block(keys, p[1])
            if out is not keys:
                keys, p[2] = out, True
    return keys


def timer_block_shift(a, b):
    """the boundary-shift rule's second form: a Test result's reads (the ANI-G block of the test-result entry) are made by
    a TIMER 1 s after the Test (stock2's result thread; ours's loop timer), so against the harness's feed pacing they may
    land before or after the next request's own calls. Two adjacent frames' concatenations count as the same calls when
    each holds that block exactly once and removing it leaves identical sequences"""
    blk = list(next(e for e in EXPECTED if e["id"] == "test-result-kept")["reads"][263])

    def count(keys):
        return sum(1 for i in range(len(keys) - len(blk) + 1) if keys[i:i + len(blk)] == blk)
    if count(a) != 1 or count(b) != 1:
        return False
    return drop_block(a, blk) == drop_block(b, blk)


def drop_block(keys, block):
    """keys without the first contiguous occurrence of block (unchanged when block is absent or empty)"""
    n = len(block)
    if not n:
        return keys
    for i in range(len(keys) - n + 1):
        if keys[i:i + n] == block:
            return keys[:i] + keys[i + n:]
    return keys


def ledger_tables(rows, frames, fa, fb, ledger):
    """the "table" entries (reply level): a Get of the table attribute + the Get next chunks that follow, per side; when
    stock2's table minus ONE `dup` entry equals ours, those frames' replies count as equal (reported); else the entry FAILS
    (ledger["fix"][id]["occurred"] False)"""
    for e in EXPECTED:
        if e["kind"] != "table":
            continue
        groups, cur = [], None
        for r in rows:
            fr = frames[r["k"]]["frame"]
            act, cls, inst = fr[2] & 0x1f, int.from_bytes(fr[4:6], "big"), int.from_bytes(fr[6:8], "big")
            if (cls, inst) != (e["cls"], e["inst"]) or int.from_bytes(fr[8:10], "big") != e["mask"]:
                continue
            if act == 9:
                cur = [r]
                groups.append(cur)
            elif act == 26 and cur is not None:
                cur.append(r)
        for g in groups:
            if all(r["reply_equal"] for r in g):
                continue

            def table(fx):
                rep = [fx.get(r["k"], {}).get("reply") for r in g]
                if not all(rep):
                    return None, None
                b = [bytes.fromhex(x) for x in rep]
                if b[0][8] != 0:
                    return None, None
                size = int.from_bytes(b[0][11:15], "big")
                return size, b"".join(x[11:40] for x in b[1:])[:size]
            sa, ta = table(fa)
            sb, tb = table(fb)
            ok = False
            if sa is not None and sb is not None and sa == sb + e["entry"] and len(ta) == sa and len(tb) == sb:
                d = bytes.fromhex(e["dup"])
                for i in range(0, len(ta), e["entry"]):
                    if ta[i:i + e["entry"]] == d and ta[:i] + ta[i + e["entry"]:] == tb:
                        ok = True
                        break
            fx = ledger["fix"].setdefault(e["id"], {"groups": 0, "ledgered": 0, "occurred": True})
            fx["groups"] += 1
            if ok:
                fx["ledgered"] += 1
                for r in g:
                    if not r["reply_equal"]:
                        r["reply_equal"] = True
                        r["ledgered"] = e["id"]
                        ledger["hits"][e["id"]] += 1
            else:
                fx["occurred"] = False


def norm_line(l, abi, ledger=None):
    """one ioctl.log line -> (key, kind) for the comparison, or None for a line that is not a driver call. The key drops
    the seq and the fd NUMBER, names the request, and cuts the in-bytes to the 7.5.1 size_in (bytes beyond it never reach
    the driver; phase 1 saw stack garbage there, run to run); a string request's tail after its NUL is masked."""
    m = TYPED.match(l)
    if m:
        dev, req, ln, inb, rest = m.group(2), int(m.group(3), 16), int(m.group(5)), m.group(6), m.group(7).strip()
        rest = re.sub(r" ?(hdr=\S+|p_data=0x[0-9a-f]+)", "", rest)   # addresses: per build, never compared
        name, size_in = abi.get((dev, req), (None, None))
        if inb is not None and size_in is not None:
            inb = inb[:2 * min(size_in, ln if ln else size_in)]
        if inb and (dev, req) in STRING_REQS:
            z = next((i for i in range(0, len(inb), 2) if inb[i:i + 2] == "00"), None)
            if z is not None:
                inb = inb[:z + 2] + ".." * ((len(inb) - z - 2) // 2)
        inb = ledger_mask(dev, req, inb, ledger)
        # a header length PAST the request's size_in is the same call to mod_onu: its dispatcher copies min(hdr.length,
        # size_in) bytes in (0x4bf34..0x4bfb0), a READ id copies size_out back whatever the length (0x4c11c..0x4c160), and
        # no handler sees the length (DATA, phase 3b). stock2 hands FIO_GPE_GEM_PORT_DELETE (size_in 4) its 28-byte
        # gpe_gem_port (the MIB reset, r604 + --then-reset); the key shows such a length as size_in
        if dev == "onu" and size_in and ln > size_in:
            ln = size_in
        key = "%s %s len=%d%s%s" % (dev, name or "0x%08x(not in the 7.5.1 ABI)" % req, ln,
                                    (" in=" + inb) if inb is not None else "", (" " + rest.split(" (")[0]) if rest else "")
        return key, ("unknown" if name is None else "typed")
    m = CLI.match(l)
    if m:
        return "%s cli %s" % (m.group(2), m.group(4)), "cli"
    m = re.match(r"^\d+ (onu|optic|sfp) WEDGED req=0x([0-9a-f]+)", l)
    if m:
        return "%s WEDGED 0x%s" % (m.group(1), m.group(2)), "wedged"
    return None


def startup_of(root):
    """the ioctl.log lines before the first popped frame: (calls, opens, waits, empties)"""
    calls, opens, waits, empty = [], [], [], 0
    for l in root.read("out/ioctl.log").decode("latin-1").splitlines():
        if " EVENT pop=" in l:
            break
        if re.match(r"^\d+ OPEN ", l):
            opens.append(l.split(" ", 1)[1])
        elif re.match(r"^\d+ (SELECT-WAIT|BACKEND) ", l):
            waits.append(l.split(" ", 1)[1])
        elif " EVENT empty" in l:
            empty += 1
        else:
            calls.append(l)
    return calls, opens, waits, empty


def stream_diff(la, lb, abi, ledger=None):
    """two ioctl line lists -> the normalised comparison: multiset, per-request order, the first ordered divergence
    (with ledger: the EXPECTED noise masks applied to both sides)"""
    import collections
    import difflib
    ka = [norm_line(l, abi, ledger) for l in la]
    kb = [norm_line(l, abi, ledger) for l in lb]
    ka = [(k, l) for k, l in zip(ka, la) if k]
    kb = [(k, l) for k, l in zip(kb, lb) if k]
    sa, sb = [k[0] for k, _ in ka], [k[0] for k, _ in kb]
    ca, cb = collections.Counter(sa), collections.Counter(sb)
    only_a, only_b = ca - cb, cb - ca

    def req_of(key):
        return " ".join(key.split()[:2])
    order_a, order_b = collections.defaultdict(list), collections.defaultdict(list)
    for k in sa:
        order_a[req_of(k)].append(k)
    for k in sb:
        order_b[req_of(k)].append(k)
    order_diff = sorted(r for r in set(order_a) | set(order_b)
                        if collections.Counter(order_a[r]) == collections.Counter(order_b[r]) and order_a[r] != order_b[r])
    first = None
    for tag, i1, i2, j1, j2 in difflib.SequenceMatcher(None, sa, sb, autojunk=False).get_opcodes():
        if tag != "equal":
            first = {"pos_a": i1, "pos_b": j1, "a": [ka[i][1] for i in range(i1, min(i2, i1 + 3))],
                     "b": [kb[j][1] for j in range(j1, min(j2, j1 + 3))], "op": tag}
            break
    unknown = sorted({k[0] for k, _ in ka + kb if k[1] == "unknown"})
    return {"n_a": len(sa), "n_b": len(sb), "distinct_a": len(ca), "distinct_b": len(cb),
            "only_a": sorted(only_a.items(), key=lambda kv: -kv[1]), "only_b": sorted(only_b.items(), key=lambda kv: -kv[1]),
            "order_differs": order_diff, "first_divergence": first, "not_in_abi": unknown,
            "equal": not only_a and not only_b and not order_diff}


def volatile_spans(msg):
    """byte ranges of a reply that hold a VOLATILE attribute (the recording's own attribute sizes, TraceTable)"""
    d = decode(msg)
    spans = []
    if not TT or not d.get("ak"):
        return spans
    if d.get("action") == 9 and "mask" in d:
        cls, mask, off = d["cls"], d["mask"], 11
    elif d.get("action") == 14 and "up_cls" in d:
        cls, mask, off = d["up_cls"], d["up_mask"], 14
    else:
        return spans
    tab = TT.tab.get(cls) or []
    for i in range(16):
        if not mask & (0x8000 >> i):
            continue
        if i >= len(tab):
            break
        size = tab[i][0]
        if (cls, i + 1) in VOLATILE:
            spans.append((off, off + size))
        off += size
    return spans


ME_SIZES = {}                                # {cls: [attr sizes]} from omcid's own ME table (--model), loaded lazily
ME_MODEL = os.path.join(HERE, "..", "..", "src", "omcid", "me_desc", "omcid751_me.json")


def me_sizes(cls):
    if not ME_SIZES:
        try:
            for c, v in json.load(open(ME_MODEL))["classes"].items():
                ME_SIZES[int(c)] = [at["size"] for at in sorted(v["attrs"], key=lambda at: at["n"])]
        except (OSError, ValueError, KeyError) as e:
            broken("cannot read omcid's ME table %s (%s)" % (ME_MODEL, e))
    return ME_SIZES.get(cls) or []


def attr_span(msg, attr):
    """(start, end) of attribute `attr` in a baseline Get response (omcid's own ME table's sizes - the trace table lays
    out 14 classes only), else None"""
    d = decode(msg)
    if not d.get("ak") or d.get("action") != 9 or "mask" not in d or not d["mask"] & (0x8000 >> (attr - 1)):
        return None
    tab = me_sizes(d["cls"])
    off = 11
    for i in range(attr):
        if i >= len(tab):
            return None
        if d["mask"] & (0x8000 >> i):
            if i == attr - 1:
                return (off, off + tab[i]) if off + tab[i] <= len(msg) else None
            off += tab[i]
    return None


# TASKS #622 (D36): the software-download ACTION answers ours knowingly gives differently from stock2-on-our-kernel (whose
# store cannot succeed: no /proc/flashinfo). An "action-reply" entry: the request's class and action, the reply's first
# content bytes exactly e["a"] (stock2) and e["b"] (ours), every differing byte inside them (hit counted)
EXPECTED += [
    {"id": "swdl-store-resent-end", "kind": "action-reply", "cls": 7, "act": 21, "a": "01", "b": "00",
     "cause": "OMCID-FIX(swdl capture): the RE-SENT End of a CRC- and size-correct MIPS uImage — stock2 1 (its store thread "
              "failed: /proc/flashinfo absent, callback 0x423670 result 0, state 0 @0x4234c4), ours 0 (stored at once, state 3 "
              "-> 0 @0x4234c8: the vendor's unit's answer)"},
    {"id": "swdl-pretend-activate", "kind": "action-reply", "cls": 7, "act": 22, "a": "03", "b": "00",
     "cause": "OMCID-FIX(swdl pretend): Activate of the stored image — stock2 3 (its RAM is_valid 0 after the failed store, "
              "0x4232f4), ours 0 (stock2's success arm 0x423360 with no SRAM / env write: the pretence)"},
    {"id": "swdl-pretend-commit", "kind": "action-reply", "cls": 7, "act": 23, "a": "03", "b": "00",
     "cause": "OMCID-FIX(swdl pretend): Commit of the stored image — stock2 3 (0x42319e), ours 0 (success arm 0x423214, no "
              "fw_setenv: the pretence)"},
    {"id": "remote-debug-reply-table", "kind": "action-reply", "cls": 158, "act": 9, "a": None, "b": None, "span": (11, 15),
     "cause": "OMCID-FIX(remote debug no exec): a Get of ME 158's reply table (attribute 3) answers its size — stock2's holds "
              "what its me_update 0x42133d / tbl_copy 0x4211cc made of the OLT's command (the output of the harmless `echo omci-test` in "
              "the hand_swdl.txt run), ours is always empty (D35: nothing is executed) — the 4 size bytes only"},
    {"id": "swdl-pretend-me7-get", "kind": "action-reply", "cls": 7, "act": 9, "a": None, "b": None, "span": (8, 28),
     "cause": "OMCID-FIX(swdl capture) / OMCID-FIX(swdl pretend): a Get of ME 7 after the store / Activate / Commit — stock2 "
              "shows the instance invalid (version zero), ours the stored image's version, valid, active / committed as the "
              "pretence says: the Get's result + mask + values (content bytes 0..19) may differ"},
]


# OMCID-FIX(default accept) — W1079, the user's rule (2026-11-03): a PROBE (a Get of an instance nobody created) is answered as an
# existing ME would — result 0, the mask cut to the model's attributes, the stock ONT's default values (zeros here) — where stock2
# answers 5 (unknown instance) and nothing. The hand IP-host feed's k6: Get of ME 135 (IP host PM history) instance 0, attr 3.
EXPECTED += [
    {"id": "default-accept-probe-135", "kind": "action-reply", "cls": 135, "act": 9, "span": (8, 40), "a": "05" + "00" * 31,
     "b": None, "b_re": r"00[0-9a-f]{4}0{58}",
     "cause": "OMCID-FIX(default accept): a Get of ME 135 instance 0 that nobody created — stock2 5 (unknown instance), ours "
              "0 + the mask + zero values (the default policy answers a probe as present, OMCI_ENGINE_DECISIONS §0)"},
]


# OMCID-FIX(get undefined attr), TASKS #686 (W1289): a Get / Get current data naming an attribute the class does not define (or
# outside the session's OMCC version) — stock2 1 with every mask 0; ours as the persona's stock ONT answers it: with no persona
# (this harness's fixtures name no maker the library has) G.988's 9 with the attribute in the optional-attribute mask; a Huawei
# serial 9 with every mask 0. Any class (ledger_get_undef). Hand feed: hand_w1289_undef.txt; hand_w935_msc.txt at --omcc 160.
EXPECTED += [
    {"id": "get-undefined-attr", "kind": "get-undef",
     "cause": "OMCID-FIX(get undefined attr): a Get of an attribute the class does not define — stock2 1 / masks 0, ours 9 "
              "with the optional-attribute mask = those attributes (G.988) or 0 (a bare-9 stock ONT), values unchanged"},
    # (W1289: the entry W1060 did not add — hand_w935_msc.txt k3 at --omcc 160 failed without it)
    {"id": "me310-a6-get", "kind": "action-reply", "cls": 310, "act": 9, "span": (8, 40), "a": "01" + "00" * 31,
     "b": None, "b_re": r"000400[0-9a-f]{8}0{50}",
     "cause": "OMCID-FIX(me310 a6 at any omcc): Get of ME 310 attr 6 (service package table) below OMCC 0xA1 — stock2 1 / "
              "masks 0, ours 0 + mask 0x0400 + the table's size (W1060)"},
]


# OMCID-FIX(onu-g logical at any omcc), 2026-10-17: below OMCC 0xA1 stock2 answers a Get of ONU-G attribute 10 / 11 / 12 with
# result 1 and every mask 0 (its OMCC gate, record 0x46ac78 mask 0x300) and refuses a Set of 12 with 9 + exec 0x0010; ours answers
# the Get (10 / 11 = the env's omci_loid / omci_lpwd, what ME 65530 answers; 12 = the stored code point 0..4) and takes the
# Set (3 + exec 0x0010 outside the code points, as stock2 at 0xA2). The baseline content bytes 8..40 (result, mask, 25 value
# bytes, optional and execution masks; a Set's result, optional, execution, zeros): stock2's EXACTLY its refusal, ours's the
# pattern. Hand feed: hand_onug_logical.txt; recordings: 2026-10-02_r604_tester2_* / 2026-10-15_daniil_run* k4 k5.
_ONUG_REFUSED_GET = "01" + "00" * 31
_ONUG_REFUSED_SET = "09" + "0000" + "0010" + "00" * 27
EXPECTED += [
    {"id": "onug-logical-get-10", "kind": "action-reply", "cls": 256, "act": 9, "span": (8, 40), "a": _ONUG_REFUSED_GET,
     "b": None, "b_re": r"000040[0-9a-f]{48}0{10}",
     "cause": "OMCID-FIX(onu-g logical at any omcc): Get of attr 10 Logical ONU ID below OMCC 0xA1 — stock2 1 / masks 0, ours "
              "0 + mask 0x0040 + the env's omci_loid (24 B)"},
    {"id": "onug-logical-get-11", "kind": "action-reply", "cls": 256, "act": 9, "span": (8, 40), "a": _ONUG_REFUSED_GET,
     "b": None, "b_re": r"000020[0-9a-f]{24}0{34}",
     "cause": "OMCID-FIX(onu-g logical at any omcc): Get of attr 11 Logical password below OMCC 0xA1 — stock2 1 / masks 0, "
              "ours 0 + mask 0x0020 + the env's omci_lpwd (12 B)"},
    {"id": "onug-logical-get-12", "kind": "action-reply", "cls": 256, "act": 9, "span": (8, 40), "a": _ONUG_REFUSED_GET,
     "b": None, "b_re": r"0000100[0-4]0{56}",
     "cause": "OMCID-FIX(onu-g logical at any omcc): Get of attr 12 Credentials status below OMCC 0xA1 — stock2 1 / masks 0, "
              "ours 0 + mask 0x0010 + the stored code point"},
    {"id": "onug-logical-get-11-12", "kind": "action-reply", "cls": 256, "act": 9, "span": (8, 40), "a": _ONUG_REFUSED_GET,
     "b": None, "b_re": r"000030[0-9a-f]{24}0[0-4]0{32}",
     "cause": "OMCID-FIX(onu-g logical at any omcc): Get of attrs 11 + 12 below OMCC 0xA1 — stock2 1 / masks 0, ours 0 + "
              "mask 0x0030 + the password and the code point"},
    {"id": "onug-logical-set-12", "kind": "action-reply", "cls": 256, "act": 8, "span": (8, 40), "a": _ONUG_REFUSED_SET,
     "b": None, "b_re": r"0{64}|0300000010" + "0{54}",
     "cause": "OMCID-FIX(onu-g logical at any omcc): Set of attr 12 below OMCC 0xA1 — stock2 9 + exec 0x0010, ours 0 (stored) "
              "or, outside the code points 0..4, 3 + exec 0x0010 (stock2's answer at 0xA2)"},
]


# TASKS #629 (8.19.3's later-G.988 attributes, src/omcid/me_desc/omcid819_later.json): stock2's records lack ME 341 attribute 7 and
# ME 268 attribute 10, so a Get naming one answers 1 with every mask 0 and a Set 9 + exec; ours answers them. The live unit's
# Huawei OLT Gets 341 attr 7 (Get and Get current data, mask 0x0200) after every PM read — x12 in the r605 recording. Hand feed:
# hand_later_g988.txt; recording: 2026-10-03_r605_pedro-live.
_LATER_REFUSED_GET = "01" + "00" * 31
EXPECTED += [
    {"id": "later-341-key-errors-get", "kind": "action-reply", "cls": 341, "act": 9, "span": (8, 40), "a": _LATER_REFUSED_GET,
     "b": None, "b_re": r"000200" + "0{58}",
     "cause": "OMCID-FIX(gem ctp pmhd key errors): Get of ME 341 attr 7 Encryption key errors — stock2 1 / masks 0 (no such "
              "attribute), ours 0 + mask 0x0200 + the value 0 (7.5.1 counts no key error)"},
    {"id": "later-341-key-errors-getcur", "kind": "action-reply", "cls": 341, "act": 28, "span": (8, 40),
     "a": _LATER_REFUSED_GET, "b": None, "b_re": r"000200" + "0{58}",
     "cause": "OMCID-FIX(gem ctp pmhd key errors): Get current data of ME 341 attr 7 — stock2 1 / masks 0, ours 0 + mask 0x0200 "
              "+ the value 0"},
    # W986 (hand_iphost_pm.txt): ME 135's creation interval. Bytes 11..26 = attributes 3..8 of a Get current data of all six
    # (mask 0x3f00); stock2's out-of-memory word is the fixture's TCPAbortOnMemory total, 1060 (proc_net/k310_netstat), its ICMP
    # errors the r660 /proc/net/snmp's 0
    {"id": "iphost-pm-baseline-at-create", "kind": "action-reply", "cls": 135, "act": 28, "span": (11, 27),
     "a": "00000000" "00000000" "0000" "0000" "0424" "0000", "b": "00" * 16,
     "cause": "OMCID-FIX(pm baseline at create): Get current data of ME 135 right after its Create — stock2 reports the "
              "counters' lifetime totals (its create's sync is a stub, so the first poll adds them), ours 0 (the baseline)"},
    {"id": "later-268-key-ring-get", "kind": "action-reply", "cls": 268, "act": 9, "span": (8, 40), "a": _LATER_REFUSED_GET,
     "b": None, "b_re": r"0000400[0-3]" + "0{56}",
     "cause": "OMCID-FIX(gem ctp key ring): Get of ME 268 attr 10 Encryption key ring — stock2 1 / masks 0, ours 0 + mask "
              "0x0040 + the stored ring 0..3"},
    {"id": "later-268-key-ring-set", "kind": "action-reply", "cls": 268, "act": 8, "span": (8, 40),
     "a": "0905000040" + "00" * 27, "b": None, "b_re": r"0{64}|0305000040" + "0{54}",
     "cause": "OMCID-FIX(gem ctp key ring): Set of ME 268 attr 10 — stock2 9 + exec 0x0040 (no such attribute), ours 0 "
              "(stored) or, outside 8.19.3's 0..3, 3 + exec 0x0040 (the record's bound; both keep the not-supported mask "
              "0x0500)"},
    {"id": "later-310-preview-get", "kind": "action-reply", "cls": 310, "act": 9, "span": (8, 40), "a": _LATER_REFUSED_GET,
     "b": None, "b_re": r"000200" + "0{58}",
     "cause": "OMCID-FIX(msc preview table): Get of ME 310 attr 7 Allowed preview groups table at OMCC 0xA1 and later — stock2 "
              "1 / masks 0 (no such attribute), ours the empty table: 0 + mask 0x0200 + size 0 (at 160 both answer 1)"},
    {"id": "msc-get-next", "kind": "action-reply", "cls": 310, "act": 26, "span": (8, 40), "a": "02" + "00" * 31,
     "b": None, "b_re": r"03(0400|0200)0{58}|00(0400|0200)[0-9a-f]{58}",
     "cause": "OMCID-FIX(msc get next): a Get-Next of ME 310 — stock2's record has no Get-Next action: 2 (not supported), "
              "masks 0; ours the framework's: 3 + the request mask with no copy / past the table's end, else 0 + mask + "
              "the chunk (W935's hand_w935_msc.txt: the empty service package table at 160 and 162)"},
    {"id": "later-268-key-ring-set-calls", "kind": "extra", "side": "ours", "act": 8, "classes": frozenset([268]),
     "mask_any": 0x0040,
     "names": frozenset(["FIO_GTC_SERIAL_NUMBER_GET", "FIO_GPE_GEM_PORT_GET", "FIO_GPE_GEM_PORT_SET",
                         "FIO_GPE_TABLE_ENTRY_GET",
                         "FIO_GPE_TABLE_ENTRY_SET", "FIO_GPE_ANI_EXCEPTION_CFG_GET", "FIO_GPE_ANI_EXCEPTION_CFG_SET",
                         "FIO_GPE_EXCEPTION_PROFILE_CFG_GET", "FIO_GPE_EXCEPTION_PROFILE_CFG_SET"]),
     "cause": "OMCID-FIX(gem ctp key ring): a Set naming ME 268 attr 10 — stock2 refuses it before its validate (no calls); "
              "ours runs the CTP's validate (its ONU-G read: FIO_GTC_SERIAL_NUMBER_GET) and, accepted, the CTP's update "
              "(the GEM port re-programmed with its unchanged values, as for any changed Set of 268; its decryption read "
              "first: FIO_GPE_GEM_PORT_GET, OMCID-FIX(gem set keeps port state))"},
    {"id": "268-set-keeps-port-state", "kind": "extra", "side": "ours", "act": 8, "classes": frozenset([268]),
     "names": frozenset(["FIO_GPE_GEM_PORT_GET"]), "words": {"FIO_GPE_GEM_PORT_SET": frozenset([0x08, 0x0c, 0x18])},
     "cause": "OMCID-FIX(gem set keeps port state) (TASKS #858): a Set of a mapped ME 268 - stock2 SETs the GEM port from a "
              "zeroed buffer (0x43b558-0x43b5b0): is_omci / is_mc / encryption_enable 0, which the 7.5.1 driver writes (a "
              "multicast port turned unicast, the Port-ID's decryption cleared); ours reads the port with "
              "FIO_GPE_GEM_PORT_GET and SETs those three as it answered. Matched only on a Set of 268 when stock2 issued no "
              "GEM_PORT_GET, and removing ours's leaves the same calls, differing (if at all) only in the SET's words +0x08 "
              "/ +0x0c / +0x18 where stock2's are 0"},
]


# OMCID-FIX(tpid unset) (W1439 part TP): an ME 171's input / output TPID left 0 (not set by create; an OLT that never Sets them)
# reaches the hardware as 0x8100 on ours. Every recorded OLT Sets both right after its Create, so the difference is the frames
# between: the Create's cfg update (both directions' FIO_GPE_EXT_VLAN_SET word 0 = output << 16 | input, the parser's fourth
# TPID), and the row writes of the same entries before the Set (action_add GETs the entry and SETs it back: the TPIDs ride
# along). A "default-halves" entry (ledger_halves): the two lists have the same calls in the same order, and every difference
# is a 2-byte half of a named request at one of its listed byte offsets reading exactly e["a"] on stock2's side and e["b"]
# on ours's
EXPECTED += [
    {"id": "tpid-unset", "kind": "default-halves", "a": "0000", "b": "8100",
     "halves": {"FIO_GPE_EXT_VLAN_SET": frozenset([8, 10]), "FIO_GPE_PARSER_CFG_SET": frozenset([14])},
     "cause": "OMCID-FIX(tpid unset): stock2 hands an unset ME 171 TPID (0) to the ext-VLAN tables (ext_vlan_modify 0x43a058) "
              "and the parser's fourth slot (0x438cb6-0x438cf2) as 0, which the packet engine writes into a frame's tag as "
              "its type (bench spare 2026-12-01: a downstream VID-12 frame left with TPID 0x0000); ours hands 0x8100. "
              "Matched only when the lists have the same calls in order and every difference is such a half: stock2 0000, "
              "ours 8100, at bytes 8 / 10 of FIO_GPE_EXT_VLAN_SET (output / input TPID) or 14 of FIO_GPE_PARSER_CFG_SET"},
]


def ledger_halves(ka, kb, ledger):
    """the "default-halves" entries (frame level, W1439 part TP): kb -> ka when the two lists have the same calls in the same
    order and every difference is a 2-byte half of a named request, at one of the entry's byte offsets, reading exactly e["a"]
    on stock2's side (ka) and e["b"] on ours's (kb); else kb unchanged (the frame stays a difference, in full)"""
    if not ledger or ka == kb or len(ka) != len(kb):
        return kb
    for e in EXPECTED:
        if e["kind"] != "default-halves":
            continue
        ok, hit = True, False
        for x, y in zip(ka, kb):
            if x == y:
                continue
            mx, my = CALL_KEY.match(x), CALL_KEY.match(y)
            if not mx or not my or mx.group(1) != my.group(1) or mx.group(4) != my.group(4) or \
                    mx.group(2) not in e["halves"] or len(mx.group(3)) != len(my.group(3)):
                ok = False
                break
            hx, hy, offs = mx.group(3), my.group(3), e["halves"][mx.group(2)]
            for o in range(0, len(hx), 4):
                if hx[o:o + 4] != hy[o:o + 4] and (o // 2 not in offs or hx[o:o + 4] != e["a"] or hy[o:o + 4] != e["b"]):
                    ok = False
            if not ok:
                break
            hit = True
        if ok and hit:
            ledger["hits"][e["id"]] += 1
            return list(ka)
    return kb


def ledger_get_undef(a, b, ledger):
    """the "get-undef" entry (TASKS #686, W1289; W1293 / W1296): a Get / Get current data stock2 answers 1 with every mask 0 (an
    attribute its class does not define) and ours 9 by one of two rules, every other byte equal:
      no persona / a bare-9 stack (W1289): the attribute mask and the execution mask 0, the optional-attribute mask holding the
        undefined attributes (G.988's) or 0 (a persona whose stock ONT answers a bare 9);
      quirk get_undefined_attr_9_masks (the G-010G-R: CIG's MecMgr, SingleGet @0x4ce6f8): the attribute mask = the attributes
        returned (their values where stock2 left the ones it read: equal bytes), the optional mask = the undefined ones (never
        overlapping it), the execution mask = defined attributes not returned (overlapping neither)"""
    act = a[2] & 0x1f
    if act not in (9, 28) or len(a) < 40:
        return False
    if a[3] == 0x0b:                     # extended: result @10, mask @11, optional @13, execution @15
        res, am, opt, ex = 10, 11, 13, 15
    else:                                # baseline: result @8, mask @9, optional @36, execution @38
        res, am, opt, ex = 8, 9, 36, 38
    if a[res] != 0x01 or b[res] != 0x09 or a[am:am + 2] != b"\0\0":
        return False
    if a[opt:opt + 2] != b"\0\0" or a[ex:ex + 2] != b"\0\0":
        return False
    bm, bo, bx = (int.from_bytes(b[i:i + 2], "big") for i in (am, opt, ex))
    if bm & bo or bx & (bm | bo) or (bm or bx) and not bo:
        return False                     # the masks of one rule: returned, undefined, not returned — disjoint, opt named
    if any(a[i] != b[i] for i in range(len(a)) if i not in (res, am, am + 1, opt, opt + 1, ex, ex + 1)):
        return False
    for e in EXPECTED:
        if e["kind"] == "get-undef":
            ledger["hits"][e["id"]] += 1
            return True
    return False


def ledger_action_reply(a, b, ledger):
    """the "action-reply" entries (TASKS #622): a reply of the entry's class and action whose differing bytes all lie in the
    entry's span, the span reading e["a"] / e["b"] when they are given"""
    cls = int.from_bytes(a[4:6], "big")
    act = a[2] & 0x1f
    if ledger_get_undef(a, b, ledger):  # TASKS #686: one class-independent entry
        return True
    diff = [i for i in range(len(a)) if a[i] != b[i]]
    for e in EXPECTED:
        if e["kind"] != "action-reply" or e["cls"] != cls or e["act"] != act:
            continue
        lo, hi = e.get("span") or (8, 8 + len(bytes.fromhex(e["a"])))
        if any(i < lo or i >= hi for i in diff):
            continue
        if e.get("b_re"):               # stock2's span exactly e["a"], ours's span matching the pattern e["b_re"]
            if a[lo:hi].hex() != e["a"] or not re.fullmatch(e["b_re"], b[lo:hi].hex()):
                continue
        elif e["a"] is not None and (a[lo:hi].hex() != e["a"] or b[lo:hi].hex() != e["b"]):
            continue
        ledger["hits"][e["id"]] += 1
        return True
    return False


def ledger_reply(ha, hb, ledger):
    """the "reply" entries: two differing replies (a = stock2, b = ours) count as equal when EVERY differing byte lies in
    one entry's attribute span and that span reads exactly e["a"] in stock2's and e["b"] in ours (hit counted)"""
    if not ledger or ha is None or hb is None:
        return False
    a, b = bytes.fromhex(ha), bytes.fromhex(hb)
    if len(a) != len(b) or a[4:6] != b[4:6]:
        return False
    if ledger_action_reply(a, b, ledger):       # TASKS #622
        return True
    skip = set(i for s, e in volatile_spans(a) + volatile_spans(b) for i in range(s, e))
    diff = [i for i in range(len(a)) if a[i] != b[i] and i not in skip]
    if not diff:
        return False
    used = []
    for e in EXPECTED:
        if e["kind"] != "reply" or int.from_bytes(a[4:6], "big") != e["cls"]:
            continue
        sp = attr_span(a, e["attr"])
        if sp and sp == attr_span(b, e["attr"]) and a[sp[0]:sp[1]].hex() == e["a"] and b[sp[0]:sp[1]].hex() == e["b"]:
            used.append((e, sp))
    covered = set(i for _, sp in used for i in range(*sp))
    if not used or any(i not in covered for i in diff):
        return False
    for e, _ in used:
        ledger["hits"][e["id"]] += 1
    return True


def reply_equal(ha, hb):
    """two replies (hex) equal outside their volatile spans? (None, None) = both absent"""
    if ha is None or hb is None:
        return ha is None and hb is None
    a, b = bytes.fromhex(ha), bytes.fromhex(hb)
    if len(a) != len(b):
        return False
    skip = set()
    for s, e in volatile_spans(a) + volatile_spans(b):
        skip.update(range(s, e))
    return all(a[i] == b[i] for i in range(len(a)) if i not in skip)


def xdiff(ra, roota, rb, rootb, frames, abi, la="stock2", lb="ours", verbose=True, show=12, ledger=None):
    """THE PHASE-2 COMPARATOR (one code path for stock2-vs-ours and for the stock2-vs-stock2 controls): the startup ioctl
    streams (normalised), every fed frame's reply (byte for byte outside volatile attributes) and the GPON ioctls each
    frame triggered (normalised)."""
    out = {"a": la, "b": lb}
    ca, oa, wa, ea = startup_of(roota)
    cb, ob, wb, eb = startup_of(rootb)
    # the "noise" and "periodic" entries are stock2's OWN nondeterminism / a timing artefact: they apply to EVERY comparison,
    # the controls' too (pled); the "fix" / "child" / "table" entries only to stock2 vs ours (ledger)
    pled = ledger if ledger is not None else ledger_new()
    if ledger is not None:                     # stock2 vs ours: the raw comparison too, so the ledger's effect is visible
        out["startup_raw"] = stream_diff(ca, cb, abi)
        ca, cb = ledger_fix(ledger_child(ca, ledger), cb, ledger)
        cb = ledger_start_extra(ca, cb, ledger)
    sd = stream_diff(ca, cb, abi, pled)
    out["startup"] = sd
    out["opens"] = {la: oa, lb: ob}
    out["waits"] = {la: wa, lb: wb}
    out["empty_reads_before_frame0"] = {la: ea, lb: eb}
    rows, nreply_diff, nioctl_diff, nboth = [], 0, 0, 0
    fa = {f["k"]: f for f in ra["frames"]}
    fb = {f["k"]: f for f in rb["frames"]}
    tdrop = ledger_test_results(frames, fa, fb, ledger) if ledger is not None else {}
    tpend = [[k, b, False] for k, bl in sorted(tdrop.items()) for b in bl]
    for k in range(len(frames)):
        x, y = fa.get(k), fb.get(k)
        r = {"k": k, "tci": frames[k]["tci"], "fed_" + la: bool(x), "fed_" + lb: bool(y),
             "reply_" + la: x and x["reply"], "reply_" + lb: y and y["reply"]}
        if x and y:
            nboth += 1
            r["reply_equal"] = reply_equal(x["reply"], y["reply"])
            if not r["reply_equal"] and ledger is not None and ledger_reply(x["reply"], y["reply"], ledger):
                r["reply_equal"] = True
                r["reply_ledgered"] = True
            ia = [norm_line(l, abi, pled) for l in ledger_child(x.get("ioctls", []), ledger)]
            ib = [norm_line(l, abi, pled) for l in y.get("ioctls", [])]
            r["_ka"] = ledger_periodic([q[0] for q in ia if q], pled, la)
            r["_kb"] = ledger_periodic([q[0] for q in ib if q], pled, lb)
            r["_kb"] = drop_pending(k, r["_kb"], tpend)
            r["_kb"] = ledger_extra(frames[k]["frame"], r["_ka"], r["_kb"], ledger)
            r["_kb"] = ledger_halves(r["_ka"], r["_kb"], ledger)
            r["_ka"] = ledger_failed_create(frames[k]["frame"], x["reply"], y["reply"], r["_ka"], r["_kb"], ledger)
            r["ioctls_equal"] = r["_ka"] == r["_kb"]
        else:
            r["reply_equal"] = False
            r["ioctls_equal"] = None
        rows.append(r)
    # the SAME ordered calls split at a different frame boundary (a deferred worker - stock2's PE 67 table update after a
    # Set of ME 309 - finishing after the next pop; measured stock2 vs stock2, anime4000: 8 frames) are one sequence: two
    # adjacent differing frames whose concatenations are identical count as equal ("boundary_shift", reported)
    nshift = 0
    for i in range(len(rows) - 1):
        r1, r2 = rows[i], rows[i + 1]
        if r1["ioctls_equal"] is False and r2["ioctls_equal"] is False and \
                (r1["_ka"] + r2["_ka"] == r1["_kb"] + r2["_kb"] or
                 timer_block_shift(r1["_ka"] + r2["_ka"], r1["_kb"] + r2["_kb"])):
            r1["ioctls_equal"] = r2["ioctls_equal"] = True
            r1["boundary_shift"] = r2["boundary_shift"] = True
            nshift += 1
    for r in rows:
        r.pop("_ka", None)
        r.pop("_kb", None)
    out["boundary_shifts"] = nshift
    if ledger is not None:
        ledger_tables(rows, frames, fa, fb, ledger)
    nreply_diff = sum(1 for r in rows if not r["reply_equal"])
    nioctl_diff = sum(1 for r in rows if r["ioctls_equal"] is False)
    # THE TEARDOWN (the GPON calls after SIGTERM: every ME's shutdown through mib_destroy, then the api tail) and the
    # driver STATE the model holds (T-CONTs, GEM ports, table entries) at the last pop and after the last onu-fd close
    def tkeys(res, side, child):
        lines = ledger_child(res.get("teardown", []), ledger) if child else res.get("teardown", [])
        if child and ledger is not None:
            lines = ledger_teardown_fix(lines, rb.get("teardown", []), ledger)
        if not child and ledger is not None:
            lines = ledger_exit_extra(ra.get("teardown", []), lines, ledger)
        return ledger_periodic([q[0] for q in (norm_line(l, abi, pled) for l in lines) if q], pled, side)
    ta, tb = tkeys(ra, la, True), tkeys(rb, lb, False)
    out["teardown"] = {"n_a": len(ta), "n_b": len(tb), "equal": ta == tb,
                       "killed": [s for s, r in ((la, ra), (lb, rb)) if r.get("killed")],
                       "diff": list(difflib.unified_diff(ta, tb, la, lb, lineterm="", n=1))[:80]}

    def body(t):                                   # the dump without its header line (pop number / fd number)
        return [l for l in (t or "").splitlines() if not l.startswith("#")]
    for key in ("state_pop", "state_close"):
        sa, sb = body(ra.get(key)), body(rb.get(key))
        sa = ledger_state(sa, sb, ledger, key)
        out[key] = {"n_a": len(sa), "n_b": len(sb), "equal": sa == sb,
                    "present": bool(ra.get(key)) and bool(rb.get(key)),
                    "diff": list(difflib.unified_diff(sa, sb, la, lb, lineterm="", n=0))[:60]}
    out["periodic_totals"] = pled.get("periodic_totals", {})
    out["frames"] = rows
    out["frames_both"] = nboth
    out["reply_diffs"] = nreply_diff
    out["ioctl_diffs"] = nioctl_diff
    if verbose:
        print("--- %s vs %s: the startup GPON ioctl streams (normalised: in-bytes cut to the 7.5.1 size_in, string tails "
              "after the NUL masked, fd numbers and seq dropped)" % (la, lb))
        print("   %s: %d calls (%d distinct), %d empty FIFO reads, opens %s" % (la, sd["n_a"], sd["distinct_a"], ea,
              ", ".join(o.split(" dev=")[1] for o in oa) or "none"))
        print("   %s: %d calls (%d distinct), %d empty FIFO reads, opens %s" % (lb, sd["n_b"], sd["distinct_b"], eb,
              ", ".join(o.split(" dev=")[1] for o in ob) or "none"))
        if sd["first_divergence"]:
            fd_ = sd["first_divergence"]
            print("   FIRST DIVERGENCE at call %d (%s) / %d (%s) [%s]:" % (fd_["pos_a"], la, fd_["pos_b"], lb, fd_["op"]))
            for l in fd_["a"]:
                print("      %-6s %s" % (la, l[:170]))
            for l in fd_["b"]:
                print("      %-6s %s" % (lb, l[:170]))
        for side, lst in ((la, sd["only_a"]), (lb, sd["only_b"])):
            if lst:
                print("   only in %s (%d distinct calls, %d total)%s:" % (side, len(lst), sum(c for _, c in lst),
                      "" if len(lst) <= show else ", the first %d" % show))
                for key, c in lst[:show]:
                    print("      %4dx %s" % (c, key[:160]))
        if sd["order_differs"]:
            print("   same calls, different order, for: %s" % ", ".join(sd["order_differs"][:show]))
        if sd["not_in_abi"]:
            print("   requests NOT in the 7.5.1 ABI tables: %s" % ", ".join(sd["not_in_abi"][:show]))
        print("--- %s vs %s: replies, frame by frame (%d frames fed to both; %d replies differ, %d frames' ioctls differ)"
              % (la, lb, nboth, nreply_diff, nioctl_diff))
        shown = 0
        for r in rows:
            if r["reply_equal"] and r["ioctls_equal"] is not False:
                continue
            if shown >= show:
                print("   ...")
                break
            shown += 1
            print("   k%-3d tci=0x%04x %s=%s" % (r["k"], r["tci"], la, (r["reply_" + la] or "none")[:96]))
            print("   %s %s=%s%s" % (" " * 15, lb, (r["reply_" + lb] or ("none" if r["fed_" + lb] else "NOT FED"))[:96],
                  "  [ioctls differ]" if r["ioctls_equal"] is False else ""))
        td = out["teardown"]
        print("--- %s vs %s: the SIGTERM teardown (%d vs %d calls, %s%s)" % (la, lb, td["n_a"], td["n_b"],
              "equal" if td["equal"] else "DIFFER", "; KILLED: " + ", ".join(td["killed"]) if td["killed"] else ""))
        for l in td["diff"][2:2 + 3 * show]:
            print("      " + l[:200])
        for key, what in (("state_pop", "the driver state at the last pop"), ("state_close", "the driver state after the "
                                                                                             "shutdown")):
            st = out[key]
            print("--- %s vs %s: %s (%d vs %d model lines, %s)" % (la, lb, what, st["n_a"], st["n_b"],
                  "NOT RECORDED" if not st["present"] else "equal" if st["equal"] else "DIFFER"))
            for l in st["diff"][2:2 + 3 * show]:
                print("      " + l[:200])
    return out


def ours_tree(path):
    """the omci-utils-ng directory a build of OUR omcid was made in (`<ong>/build/mips/<file>` with `<ong>/src/presets`), or None"""
    p = os.path.realpath(path)
    mips = os.path.dirname(p)
    ong = os.path.dirname(os.path.dirname(mips))
    if os.path.basename(mips) == "mips" and os.path.basename(os.path.dirname(mips)) == "build" and \
            os.path.isdir(os.path.join(ong, "src", "presets")):
        return ong
    return None


def ours_library_tree(path):
    """(the omci-utils-ng tree whose persona library goes with the build PATH, why): the build's own tree; a build in no tree
    gets this harness's tree's (one OUR build per run only: --ours-b refuses it, check_uci_and_trees)"""
    t = ours_tree(path)
    if t:
        return t, "%s (the build's own tree)" % t
    h = os.path.realpath(os.path.join(HERE, "..", ".."))
    return h, "%s (this harness's tree: %s is in no omci-utils-ng tree)" % (h, path)


# W1334 T12: THE IMAGE'S LIBRARY. The box gets what the image gets under /usr/share/omci-ng — read from the package's own install
# recipe (the image tree's package/gpon/omci-utils-ng/Makefile, its `$(INSTALL_DATA) $(PKG_BUILD_DIR)/SRC $(1)/usr/share/omci-ng/…`
# lines, and its `$(CP) $(PKG_BUILD_DIR)/DIR/. $(1)/usr/share/omci-ng/…/` lines: a directory copied whole, an empty one included —
# W1334 part M1c (2): mib_rows/, empty while no model has rows), never from a list kept here: this harness's own list had lost a
# directory of the library (a model's compiled rows, mib_rows/), so a model with rows could not be replayed, and a hand list
# beside the recipe can drift from it either way. Each form as the build runs it: an install glob matching nothing fails the
# build (BROKEN here), a directory copied whole needs the directory and nothing in it.
PKG_RECIPE = "package/gpon/omci-utils-ng/Makefile"
SHARE = "usr/share/omci-ng/"
_INSTALL_DATA = re.compile(r"^\s*\$\(INSTALL_DATA\)\s+\$\(PKG_BUILD_DIR\)/(\S+)\s+\$\(1\)/(\S+)\s*$")
_CP_DIR = re.compile(r"^\s*\$\(CP\)\s+\$\(PKG_BUILD_DIR\)/(\S+/\.)\s+\$\(1\)/(\S+/)\s*$")


def image_tree_of(a):
    """the OpenWrt tree whose package recipe the box follows: --image-tree, else $CORPUS_OWRT (corpus_run's), else the
    openwrt-build/openwrt of the checkout this harness is in (a git worktree's: the main checkout's), else '' (refused later)"""
    t = getattr(a, "image_tree", "") or os.environ.get("CORPUS_OWRT") or ""
    if t:
        return t
    repo = os.path.realpath(os.path.join(HERE, "..", "..", ".."))
    if os.path.isdir(os.path.join(repo, "openwrt-build", "openwrt")):
        return os.path.join(repo, "openwrt-build", "openwrt")
    r = subprocess.run(["git", "-C", repo, "rev-parse", "--path-format=absolute", "--git-common-dir"], capture_output=True,
                       text=True)
    main = os.path.dirname(r.stdout.strip()) if r.returncode == 0 and r.stdout.strip() else ""
    return os.path.join(main, "openwrt-build", "openwrt") if main else ""


def library_recipe(image_tree):
    """[(SRC relative to the package's build dir = an omci-utils-ng tree, DST relative to the root)] of the persona library as
    the package installs it — the recipe's lines into /usr/share/omci-ng whose SRC is the library's: lib_dist's output (build/)
    or the templates (src/presets/); the package's other files there (its SOURCE note, the agent guide, …) are not the
    library's — in the recipe's order. A SRC ending `/.` is a directory the recipe copies whole (`$(CP)`)"""
    mk = os.path.join(image_tree or "", PKG_RECIPE)
    if not image_tree or not os.path.isfile(mk):
        broken("the image's package recipe %s is not there (--image-tree: the OpenWrt tree the image is built from)" % mk)
    out = []
    for l in open(mk, encoding="utf-8", errors="replace"):
        m = _INSTALL_DATA.match(l) or _CP_DIR.match(l)
        if m and m.group(2).startswith(SHARE) and m.group(1).startswith(("build/", "src/presets/")):
            out.append((m.group(1), m.group(2)))
    if not any(d == SHARE + "personas.json" for s, d in out):
        broken("%s installs no %spersonas.json: not the omci-utils-ng package's recipe" % (mk, SHARE))
    return out


def install_library(R, top, image_tree, lib_index=None):
    """lay the persona library into the box at R as the image's recipe installs it: every SRC from the tree `top`, every
    destination directory emptied first. `lib_index` (corpus_run --library: another index, e.g. the shipped library without
    the device under test) stands for build/personas.json, and the documents and templates beside it (oem_tables/, mib_rows/,
    persona/) for the build's / src/presets' when it brings its own (the tree's otherwise). Then every document the installed index names (a model's rows mib_rows/<id>.json, an OEM table
    oem_tables/<sha256>.json) must be in the box: one the image would not carry is a broken replay, never a model silently out
    of force (omcid refuses a model whose document is absent and runs on without it). A tree from before the compiled library
    (no src/presets/lib_dist.py: its src/presets/personas.json was the file) installs that file and its templates, said so.
    -> the recipe's path, or that note"""
    lib = os.path.join(top, "src", "presets")
    os.makedirs(os.path.join(R, SHARE, "persona"), exist_ok=True)
    if not os.path.isfile(os.path.join(lib, "lib_dist.py")):
        src = os.path.join(lib, "personas.json")
        if os.path.isfile(src):
            shutil.copyfile(src, os.path.join(R, SHARE, "personas.json"))
            for t in sorted(os.listdir(os.path.join(lib, "persona"))):
                shutil.copyfile(os.path.join(lib, "persona", t), os.path.join(R, SHARE, "persona", t))
        return "a tree from before the compiled library: its src/presets/personas.json and persona/"
    rules = library_recipe(image_tree)
    for d in sorted({d for s, d in rules if d.endswith("/")}):
        shutil.rmtree(os.path.join(R, d), ignore_errors=True)
        os.makedirs(os.path.join(R, d))
    for src, dst in rules:
        if src.endswith("/."):   # (a directory copied whole — `$(CP) DIR/.`: the directory required, none of its files)
            rel = src[len("build/"):-2] if src.startswith("build/") else src[len("src/presets/"):-2]
            d = os.path.join(os.path.dirname(os.path.abspath(lib_index)), rel) if lib_index else ""
            d = d if d and os.path.isdir(d) else os.path.join(top, src[:-2])
            if not os.path.isdir(d):
                broken("the image's recipe copies %s/ whole into /%s; %s has no such directory — the package build would "
                       "fail there (make -C omci-utils-ng library)" % (src[:-2], dst, os.path.normpath(top)))
            for f in sorted(os.listdir(d)):
                if os.path.isfile(os.path.join(d, f)):
                    shutil.copyfile(os.path.join(d, f), os.path.join(R, dst, f))
            continue
        got = sorted(glob.glob(os.path.join(top, src)))
        if lib_index and src == "build/personas.json":
            got = [lib_index]
        elif lib_index and src.startswith(("build/", "src/presets/")):
            rel = src[len("build/"):] if src.startswith("build/") else src[len("src/presets/"):]
            got = sorted(glob.glob(os.path.join(os.path.dirname(os.path.abspath(lib_index)), rel))) or got
        if not got:
            broken("the image's recipe installs %s into /%s; %s holds none (make -C omci-utils-ng library)" % (
                src, dst, os.path.normpath(top)))
        if not dst.endswith("/") and len(got) != 1:
            broken("the image's recipe installs %s as the one file /%s; %d match" % (src, dst, len(got)))
        for f in got:
            shutil.copyfile(f, os.path.join(R, dst, os.path.basename(f)) if dst.endswith("/") else os.path.join(R, dst))
    try:
        idx = json.load(open(os.path.join(R, SHARE, "personas.json")))
    except (OSError, ValueError) as e:
        broken("the installed library index cannot be read: %s" % e)
    need = ["mib_rows/%s.json" % m.get("id") for m in idx.get("models") or [] if m.get("mib_rows") is True]
    need += ["oem_tables/%s.json" % t.get("sha256") for t in idx.get("oem_tables") or []]
    gone = [n for n in need if not os.path.isfile(os.path.join(R, SHARE, n))]
    if gone:
        broken("the library names %d document(s) the image's recipe does not put in the box (%s): %s — the image would run "
               "those models without them (omcid takes the model out of force)" % (
                   len(gone), os.path.join(image_tree, PKG_RECIPE), ", ".join(gone[:6])))
    return os.path.join(image_tree, PKG_RECIPE)


def gpon_onu_options():
    """the bare names of every gpon.onu option of the option table (src/common/gpon_keys.h, read by tools/gpon_keys_src.py)"""
    sys.path.insert(0, os.path.join(HERE, ".."))
    import gpon_keys_src
    try:
        return {r["key"][len("gpon.onu."):] for r in gpon_keys_src.read() if r["key"].startswith("gpon.onu.")}
    except gpon_keys_src.Broken as e:
        broken("the option table (src/common/gpon_keys.h) cannot be read: %s" % e)


def check_uci_and_trees(a, options):
    """W1334 T5.3: refuse, by name, an argument the run would not test as it says — before any work. Returns the refusal text
    or None. --uci: OPTION=VALUE, OPTION the bare name of a gpon.onu option of the option table (`gpon.onu.persona=X` was
    written as an option literally named so: the run exited 0 having set nothing omcid reads), VALUE without a quote or a
    newline (written as '…'); it edits OUR side, read only by phase 2 or --ours-b, and only when OUR omcid configures itself
    (--ours-argv none). Given stock2's -p, omcid_config.c resolves no option (identity, persona, template: nothing); omcid_main.c
    still reads gpon.onu.olt_fw_download and gpon.onu.omci_record at its start — --ours-argv none reads those too, so the
    refusal costs no test. --ours-b: each build's persona library is its own tree's, so both must be builds inside a tree."""
    for spec in a.uci:
        m = re.fullmatch(r"([^=]*)=(.*)", spec, re.S)
        name, value = (m.group(1), m.group(2)) if m else (spec, None)
        if value is None or not re.fullmatch(r"[a-z0-9_]+", name):
            hint = (" (the bare option name: --uci %s=%s)" % (name.rsplit(".", 1)[-1], value)) if value is not None and "." in name \
                else ""
            return "--uci %r: want OPTION=VALUE, OPTION the bare name of a gpon.onu option%s" % (spec, hint)
        if name not in options:
            return "--uci %r: no option gpon.onu.%s in the option table (src/common/gpon_keys.h): OUR omcid reads nothing by " \
                   "that name" % (spec, name)
        if "'" in value or "\n" in value:
            return "--uci %r: a value with a quote or a newline is not supported" % spec
    if a.uci:
        if not a.ours:
            return "--uci edits OUR side's configuration: it needs --ours"
        if not a.ours_b and ((a.reload and a.reload_only) or a.fallback or a.record_setting or a.log_target):
            return "--uci is read by phase 2 (or --ours-b), which this run does not start (--reload-only / --fallback / " \
                   "--record-setting / --log-target)"
        if a.ours_argv == "stock2":
            return "--uci needs --ours-argv none: with stock2's argv (the default) OUR omcid takes its configuration from the " \
                   "command line (a -p start resolves no UCI option: no identity, persona or template), so --uci %s would " \
                   "not reach it; --ours-argv none reads every option (omcc too, its OMCC version from -o)" % " --uci ".join(a.uci)
    if a.ours_b:
        for flag, path in (("--ours", a.ours), ("--ours-b", a.ours_b)):
            if not ours_tree(path):
                return "%s %s: not a build inside an omci-utils-ng tree (<tree>/build/mips/…): with --ours-b each side runs " \
                       "on its own tree's persona library, which cannot be known for it" % (flag, path)
    return None


def selftest_args():
    """known answers of check_uci_and_trees and ours_library_tree (no qemu, no stock2, no build)"""
    import argparse
    opts = gpon_onu_options()
    fails = 0
    with tempfile.TemporaryDirectory(prefix="omxd_args_") as d:
        trees = {}
        for t in ("A", "B"):
            ong = os.path.join(d, t, "omci-utils-ng")
            os.makedirs(os.path.join(ong, "src", "presets"))
            os.makedirs(os.path.join(ong, "build", "mips"))
            trees[t] = os.path.join(ong, "build", "mips", "omcid_xdiff")
            open(trees[t], "w").close()
        loose = os.path.join(d, "omcid_xdiff")
        open(loose, "w").close()

        def ns(**kw):
            base = dict(uci=[], ours=trees["A"], ours_b="", ours_argv="stock2", reload=[], reload_only=False, fallback=False,
                        record_setting=False, log_target=False)
            base.update(kw)
            return argparse.Namespace(**base)
        cases = [
            ("--uci persona=X --ours-argv none -> accepted", ns(uci=["persona=X"], ours_argv="none"), None),
            ("--uci persona=X --ours-argv omcc (-o alone, the rest from UCI) -> accepted",
             ns(uci=["persona=X"], ours_argv="omcc"), None),
            ("--uci gpon.onu.persona=X -> refused, naming the bare form", ns(uci=["gpon.onu.persona=X"], ours_argv="none"),
             "--uci persona=X"),
            ("--uci persona (no =) -> refused", ns(uci=["persona"], ours_argv="none"), "want OPTION=VALUE"),
            ("--uci no_such_option_t5=1 -> refused (not in the option table)", ns(uci=["no_such_option_t5=1"], ours_argv="none"),
             "no option gpon.onu.no_such_option_t5"),
            ("--uci persona=a'b -> refused (a quote)", ns(uci=["persona=a'b"], ours_argv="none"), "quote"),
            ("--uci persona=X with the default --ours-argv stock2 -> refused", ns(uci=["persona=X"]), "--ours-argv none"),
            ("--uci persona=X without --ours -> refused", ns(uci=["persona=X"], ours="", ours_argv="none"), "needs --ours"),
            ("--uci persona=X --reload-only -> refused (phase 2 does not run)",
             ns(uci=["persona=X"], ours_argv="none", reload=["gpon.onu.x=1"], reload_only=True), "does not start"),
            ("--uci persona=X --ours-b (two trees) --ours-argv none -> accepted",
             ns(uci=["persona=X"], ours_argv="none", ours_b=trees["B"]), None),
            ("--ours-b with a build in no tree -> refused", ns(ours_b=loose), "not a build inside"),
            ("--ours (in no tree) alone, no --uci -> accepted", ns(ours=loose), None),
        ]
        for why, a, want in cases:
            got = check_uci_and_trees(a, opts)
            ok = got is None if want is None else (got is not None and want in got)
            fails += not ok
            print("  %-4s %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else " (got %r)" % got))
        tree_of = lambda b: os.path.realpath(os.path.dirname(os.path.dirname(os.path.dirname(b))))
        lib = [("the library of a build in tree A is tree A's", ours_library_tree(trees["A"])[0], tree_of(trees["A"])),
               ("the library of a build in tree B is tree B's", ours_library_tree(trees["B"])[0], tree_of(trees["B"])),
               ("the library of a build in no tree is this harness's tree's", ours_library_tree(loose)[0],
                os.path.realpath(os.path.join(HERE, "..", "..")))]
        for why, got, want in lib:
            ok = got == want
            fails += not ok
            print("  %-4s %s%s" % ("PASS" if ok else "FAIL", why, "" if ok else " (got %r)" % got))
    if "persona" not in opts or len(opts) < 20:
        fails += 1
        print("  FAIL the option table: %d gpon.onu options read, persona %s" % (len(opts), "in" if "persona" in opts else "missing"))
    print("omcid_exec_diff --selftest-args: %s" % ("FAIL" if fails else "OK"))
    return 1 if fails else 0


def check_ours_elf(path):
    """--ours must be the INSTRUMENTED build (make ... omcid-xdiff-bin): a big-endian MIPS executable for musl (a DYNAMIC one
    since the libuci / libubus step, 2026-10-14: its interpreter is musl's loader, never uClibc's) carrying omcidev_wrap.c's
    marker. An uninstrumented daemon would issue its ioctls on the chroot's regular files - every answer an ENOTTY, nothing
    recorded - so it is refused here as a BROKEN PROBE."""
    if not os.path.isfile(path):
        broken("--ours %s: no such file" % path)
    b = open(path, "rb").read()
    if b[:4] != b"\x7fELF" or b[4] != 1 or b[5] != 2 or struct.unpack(">H", b[18:20])[0] != 8:
        broken("--ours %s is not a 32-bit big-endian MIPS ELF" % path)
    interp = omcid_runtime.interp_and_needed(path)[0]
    if interp and "ld-musl" not in interp:
        broken("--ours %s asks for the interpreter %s: OUR omcid is a musl program (is this stock2's omcid?)" % (path, interp))
    if WRAP_MARKER not in b:
        broken("--ours %s does not carry the omcidev_wrap marker: build the instrumented daemon with `make -C omci-utils-ng "
               "omcid-xdiff-bin` (build/mips/omcid_xdiff; the Makefile -includes tools/omcid_exec_diff/xdiff.mk)" % path)
    # 2026-10-18: a run on THIS tree's own build/mips/omcid_xdiff that predates its sources compared YESTERDAY's daemon and said
    # "0 differ" for code it never ran (the orchestrator's cli_xdiff pass after the W800/W802 merges). The default build path of
    # this tree must be at least as new as every source it is built from; another path (a base commit's daemon) is the
    # caller's deliberate choice and is not checked.
    # The question is make's own (`make -q`): since 2026-11-30 every MIPS compile's prerequisites are the compiler's list
    # (tools/depcc.sh), so make knows exactly which files the daemon was built from. (A hand model of them stood here: W893,
    # 2026-10-24 — a src/common .c file the daemon does not link, edited by another agent, made every run BROKEN with no rebuild
    # able to cure it.)
    top = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
    if os.path.realpath(path) == os.path.join(top, "build", "mips", "omcid_xdiff"):
        env = {k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES")}
        q = subprocess.run(["make", "-C", top, "-q", "build/mips/omcid_xdiff"], capture_output=True, text=True, env=env)
        if q.returncode == 1:
            broken("--ours %s is OLDER than its sources (make would rebuild it): rebuild with `make -C omci-utils-ng "
                   "omcid-xdiff-bin`" % path)
        if q.returncode != 0:
            broken("--ours %s: `make -q build/mips/omcid_xdiff` answered rc %d: %s"
                   % (path, q.returncode, (q.stderr or q.stdout).strip()[-300:]))


def tail(path, n=2500):
    try:
        return open(path, "rb").read()[-n:].decode("latin-1")
    except OSError:
        return ""


def selftest_library(image_tree=None):
    """W1334 T12: install_library's known answers on a synthetic tree and image recipe (no qemu): the box gets what the recipe
    installs (a model's rows included once the recipe ships them), a model whose rows document the image would not carry is a
    BROKEN replay (the mutant: the recipe without the line), --library's index with its own documents or the tree's; the rows
    directory copied whole (W1334 part M1c (2), the recipe's `$(CP) DIR/.` form): EMPTY with no model with rows (not broken),
    MISSING broken (the build would fail); then the REAL image recipe is read (its library lines named — a positive control of
    the parser, not a verdict on the image)"""
    fails = []

    def expect(name, got, want):
        ok = got == want
        fails.append(name) if not ok else None
        print("  %-4s %s%s" % ("PASS" if ok else "FAIL", name, "" if ok else " (got %r, want %r)" % (got, want)))

    def recipe(d, lines):
        os.makedirs(os.path.join(d, os.path.dirname(PKG_RECIPE)), exist_ok=True)
        open(os.path.join(d, PKG_RECIPE), "w").write("define Package/x/install\n" + "".join(
            ("\t$(CP) $(PKG_BUILD_DIR)/%s $(1)/%s\n" if x[0].endswith("/.") else "\t$(INSTALL_DATA) $(PKG_BUILD_DIR)/%s $(1)/%s\n")
            % x for x in lines) + "endef\n")

    def run(*args):
        try:
            return install_library(*args), None
        except SystemExit as e:
            return None, e.code
    base = [("build/personas.json", SHARE + "personas.json"), ("build/oem_tables/*.json", SHARE + "oem_tables/"),
            ("src/presets/persona/*.ini", SHARE + "persona/")]
    rows = ("build/mib_rows/.", SHARE + "mib_rows/")   # (the real recipe's form: the directory copied whole)
    with tempfile.TemporaryDirectory(prefix="oxd_lib_") as t:
        top, img, img0 = os.path.join(t, "ong"), os.path.join(t, "img"), os.path.join(t, "img0")
        for d in ("build/oem_tables", "build/mib_rows", "src/presets/persona"):
            os.makedirs(os.path.join(top, d))
        open(os.path.join(top, "src/presets/lib_dist.py"), "w").write("# the compiled library's tree\n")
        open(os.path.join(top, "src/presets/persona/m.ini"), "w").write("[m]\n")
        open(os.path.join(top, "build/oem_tables/ab12.json"), "w").write("{}\n")
        open(os.path.join(top, "build/mib_rows/rowsy.json"), "w").write("{}\n")
        idx = {"format": 4, "models": [{"id": "rowsy", "mib_rows": True}, {"id": "texty"}],
               "oem_tables": [{"id": "t", "sha256": "ab12"}]}
        json.dump(idx, open(os.path.join(top, "build/personas.json"), "w"))
        recipe(img, base + [rows])
        recipe(img0, base)
        R = os.path.join(t, "R")
        got, rc = run(R, top, img)
        expect("the recipe with the rows line: every file it names in the box (index, table, rows, template)",
               (rc, sorted(os.path.relpath(os.path.join(dp, f), R) for dp, _d, fs in os.walk(R) for f in fs)),
               (None, sorted(SHARE + x for x in ("personas.json", "oem_tables/ab12.json", "mib_rows/rowsy.json",
                                                 "persona/m.ini"))))
        expect("the mutant - the recipe without the rows line: a rows model's document missing -> BROKEN (rc 2)",
               run(os.path.join(t, "R0"), top, img0)[1], 2)
        os.rename(os.path.join(top, "build/mib_rows/rowsy.json"), os.path.join(top, "build/mib_rows/other.json"))
        expect("the mutant - the library lacks the model's rows document -> BROKEN (rc 2)",
               run(os.path.join(t, "R1"), top, img)[1], 2)
        os.rename(os.path.join(top, "build/mib_rows/other.json"), os.path.join(top, "build/mib_rows/rowsy.json"))
        # no model with rows: the directory lib_dist writes EMPTY — copied whole, nothing in it, not broken; MISSING: broken
        os.rename(os.path.join(top, "build/mib_rows/rowsy.json"), os.path.join(t, "rowsy.json"))
        json.dump(dict(idx, models=[{"id": "texty"}]), open(os.path.join(top, "build/personas.json"), "w"))
        got, rc = run(os.path.join(t, "R5"), top, img)
        expect("no model with rows: the EMPTY rows directory copied whole - the box's mib_rows/ empty, not broken",
               (rc, os.listdir(os.path.join(t, "R5", SHARE, "mib_rows"))), (None, []))
        os.rmdir(os.path.join(top, "build/mib_rows"))
        expect("the rows directory MISSING (the build's copy would fail) -> BROKEN (rc 2)", run(os.path.join(t, "R6"), top, img)[1],
               2)
        os.makedirs(os.path.join(top, "build/mib_rows"))
        os.rename(os.path.join(t, "rowsy.json"), os.path.join(top, "build/mib_rows/rowsy.json"))
        json.dump(idx, open(os.path.join(top, "build/personas.json"), "w"))
        lib = os.path.join(t, "lib")
        os.makedirs(os.path.join(lib, "oem_tables"))
        json.dump(dict(idx, oem_tables=[{"id": "t", "sha256": "cd34"}]), open(os.path.join(lib, "p.json"), "w"))
        open(os.path.join(lib, "oem_tables/cd34.json"), "w").write("{}\n")
        os.makedirs(os.path.join(lib, "persona"))
        open(os.path.join(lib, "persona/own.ini"), "w").write("[own]\n")
        R2 = os.path.join(t, "R2")
        run(R2, top, img, os.path.join(lib, "p.json"))
        expect("--library: its index, its own table documents and templates, the tree's rows (it brings none)",
               sorted(os.listdir(os.path.join(R2, SHARE, "oem_tables"))) + sorted(os.listdir(os.path.join(R2, SHARE, "mib_rows"))) +
               sorted(os.listdir(os.path.join(R2, SHARE, "persona"))), ["cd34.json", "rowsy.json", "own.ini"])
        expect("no recipe at the image tree -> BROKEN (rc 2)", run(os.path.join(t, "R4"), top, os.path.join(t, "none"))[1], 2)
        recipe(img, base + [rows, ("SOURCE", SHARE + "SOURCE"), ("src/agent/GUIDE.md", SHARE + "GUIDE.md")])
        expect("the package's other files there (made at package time, not the library's) are not read",
               [s_ for s_, d_ in library_recipe(img)], [x[0] for x in base] + [rows[0]])
        os.unlink(os.path.join(top, "src/presets/lib_dist.py"))
        open(os.path.join(top, "src/presets/personas.json"), "w").write("{}\n")
        expect("a tree from before the compiled library: its src/presets/personas.json, said so",
               run(os.path.join(t, "R3"), top, img)[0].startswith("a tree from before"), True)
    real = image_tree if image_tree is not None else image_tree_of(argparse.Namespace())
    if real and os.path.isfile(os.path.join(real, PKG_RECIPE)):
        rl = library_recipe(real)
        print("  the real recipe %s: %d line(s) into /%s: %s" % (os.path.join(real, PKG_RECIPE), len(rl), SHARE,
                                                                ", ".join(s for s, d in rl)))
        expect("the real recipe installs the library's index (the parser reads it)", any(d == SHARE + "personas.json"
                                                                                         for s, d in rl), True)
        print("  the real recipe %s a model's rows (mib_rows/)" % ("installs" if any("mib_rows" in d for s, d in rl) else
                                                                  "DOES NOT install"))
    else:
        print("  the real recipe: no image tree here (%s) - not read" % real)
    print("omcid_exec_diff --selftest-library: %s" % ("FAIL" if fails else "OK"))
    return 1 if fails else 0


def main():
    if sys.argv[1:] == ["--selftest-args"]:      # (before the parser: it needs no --stock2 / --cc)
        return selftest_args()
    if sys.argv[1:2] == ["--selftest-library"] and len(sys.argv) <= 3:
        return selftest_library(sys.argv[2] if len(sys.argv) == 3 else None)
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--stock2", required=True, help="stock2 rootfs (unpacked/stock2/rootfs)")
    ap.add_argument("--cc", required=True, help="cross gcc (mips-openwrt-linux-gcc)")
    ap.add_argument("--recording", default="", help="a run-omci_trace.scrubbed.txt whose downstream prefix is fed")
    ap.add_argument("--max-frames", type=int, default=0, help="feed at most N frames of the recording (default 0 = all)")
    ap.add_argument("--hand", action="store_true", help="feed the hand-built G.988 frames instead of a recording")
    ap.add_argument("--hand-file", default="", help="feed the frames of this file instead (`TCI ACTION CLASS INSTANCE "
                    "[HEX]` per line, `pause SECONDS` = the OLT waits after the frame above; implies --hand)")
    ap.add_argument("--ior", action="append", default=[], metavar="REQ[.IDX]=HEX",
                    help="an extra typed-read fixture for BOTH daemons (repeatable): the reply bytes of request REQ (hex), "
                    "for an _IOWR whose first in-word is IDX when given (zero-padded to the request's size) — e.g. "
                    "c4140508.1=0000000100000040 = ext-VLAN entry 1 with max_vlans 64; the driver model keeps no ext-VLAN "
                    "objects, so a translation that needs room is reachable only this way")
    ap.add_argument("--env", action="append", default=[], metavar="NAME=VALUE",
                    help="an extra U-Boot env variable both daemons read through fw_printenv (e.g. omci_loid=TESTLOID0001; "
                         "repeatable; SYNTHETIC values only — a recording's credentials are never the fixture)")
    ap.add_argument("--in-cap", type=int, default=0, metavar="N",
                    help="record (and compare) up to N in-bytes of every typed request (4..1100; default: the driver "
                    "model's 512) — 1044 makes a whole gpe_ext_vlan SET visible, its treatments included")
    ap.add_argument("--omcc", type=int, default=160, help="the -o (OMCC version) both daemons get (default 160 = omcid.sh's "
                    "default; 162 = OMCC 0xA2, the attributes / codes G.988 added later)")
    ap.add_argument("--ours", default="", help="PHASE 2: OUR instrumented omcid (build/mips/omcid_xdiff), run on the same "
                    "feed and compared with stock2's (startup ioctl stream, every reply, every frame's ioctls)")
    ap.add_argument("--image-tree", default="", metavar="DIR",
                    help="the OpenWrt tree the image is built from: OUR side's persona library is installed as ITS package "
                    "recipe installs it (package/gpon/omci-utils-ng/Makefile; default $CORPUS_OWRT, else this checkout's "
                    "openwrt-build/openwrt)")
    ap.add_argument("--library", default="", metavar="INDEX", help="OUR side's persona library index in place of the tree's "
                    "build/personas.json (the documents and templates beside it where it brings its own, else the tree's)")
    ap.add_argument("--ours-b", default="", help="TASKS #632 N2.0: a SECOND instrumented build of OUR omcid; the A/B twin "
                    "runs (A = --ours, B = --ours-b) replace the stock2 phases: start-up, replies, frames' ioctls, teardown, "
                    "driver state, the OMCI ring, what each side counted, the end MIB (`mda`), the env writes - compared with no ledger")
    ap.add_argument("--ours-b-mutant", default="", help="side B's driver-traffic mutant (the --ours-mutant SPECs): the "
                    "comparator's can-FAIL control")
    ap.add_argument("--uci", action="append", default=[], metavar="OPTION=VALUE",
                    help="/etc/config/gpon section onu's OPTION set before the daemon starts (repeatable): with --ours-b on both "
                    "sides, with --ours alone (stock2 vs ours) on OUR side only")
    ap.add_argument("--ours-argv", choices=OURS_ARGV_MODES, default="stock2",
                    help="OUR omcid's argv: stock2 = the same options stock2's gets (-d -p -o -i [-g1] -l; default), "
                    "none = no arguments, omcc = -o <--omcc> alone (every other setting from UCI)")
    ap.add_argument("--ours-mutant", default="", help="the expected-difference ledger's MUTANT of OUR daemon's traffic "
                    "(omcidev_wrap.c): testmode = ours issues ONU_TEST_MODE_SET a second time, before its first onu call (TASKS #622: "
                    "ours issues stock2's row itself — an extra, unledgered call); "
                    "drop:0x<req> = ours's first call with that id is swallowed. The ledgered verdict must FAIL")
    ap.add_argument("--abi-dir", default=os.path.join(HERE, "..", "..", "..", "port_scoping", "oracle_751"),
                    help="the oracle-derived ABI tables abi_{onu,optic}_751.json (in-size of every request, read-only)")
    ap.add_argument("--controls", action="store_true", help="also run the controls (protocol + mutation; with --ours "
                    "also the comparator's own: stock2 vs stock2 must agree, stock2 vs the mutant must differ)")
    ap.add_argument("--selftest-rc2", choices=("no-loop", "no-pop", "bad-encoder"), default="",
                    help="SELF-TEST of the rc-2 paths: no-loop = /dev/onu0 absent in ours's chroot (the daemon cannot "
                    "open it); no-pop = no frame is ever released to ours (both need --ours); bad-encoder = one text-fixed "
                    "bit of the first encoded request flipped before the encoder's proof (needs --recording)")
    ap.add_argument("--trace-dec", default=os.path.join(HERE, "..", "..", "src", "trace", "trace_dec.c"),
                    help="omci_trace's decoder source: its attribute table renders our replies like the recording (read-only)")
    ap.add_argument("--feed", choices=("all", "prefix"), default="all", help="all (default): every downstream request the "
                    "encoder can lay out, in recording order (omci_encode.py); prefix: phase 1's feed (Get / MIB reset / "
                    "upload / alarms, up to the first other request)")
    ap.add_argument("--start", choices=("auto", "first", "reset"), default="auto", help="where the feed begins: first = "
                    "the first record; reset = the first MIB reset; auto (default) = reset when the ring wrapped (the "
                    "recording does not begin at #1), else first")
    ap.add_argument("--snapshot", default="", help="the tester's MIB snapshot (default: run-mib.scrubbed.txt beside the "
                    "recording) - the source of the attribute values the text does not print")
    ap.add_argument("--no-snapshot", action="store_true", help="encode without any snapshot (those bytes zero-filled)")
    ap.add_argument("--from-mib", default="", help="a provisioned MIB (omci-ng mib.json / omci_mib --json): the OLT "
                    "session that built it is rebuilt from its history (mib2rec.py, into the work dir) and fed, with the "
                    "same document as the snapshot - both daemons aimed at that OLT's END STATE (use with --mibcompare); "
                    "with --recording too, the rebuilt session is fed FIRST, then the recording")
    ap.add_argument("--mibcompare", action="store_true", help="after the feed, Get every readable non-table attribute of "
                    "every ME the last snapshot holds: the daemon's whole MIB vs the unit's (reported, not failed; "
                    "stock2 vs ours compares the replies byte for byte)")
    ap.add_argument("--readback", action="store_true", help="append Gets that read back every snapshot-sourced value "
                    "and compare the daemon's stored value with the snapshot (the encoder's end-to-end proof)")
    ap.add_argument("--model", default=os.path.join(HERE, "..", "..", "src", "omcid", "me_desc", "omcid751_me.json"),
                    help="omcid's ME table (read-only)")
    ap.add_argument("--host-cc", default="gcc", help="host C compiler for the encoder's helper (trace_bytes.c)")
    ap.add_argument("--mib", default="", help="MIB template under stock2 etc/mibs (default: the one the recording's own "
                    "report names — omcid's start line / omcid.json in the logger's captures beside it; BROKEN when it names "
                    "two; %s when it names none, or with --hand / no recording; the run prints which and why)" % DEFAULT_MIB)
    ap.add_argument("--which-mib", action="store_true", help="print the template this run would use and why, then exit "
                    "(rc 0; rc 2 = BROKEN: the report names two, or one stock2 has no copy of)")
    ap.add_argument("--cli", action="append", default=[], metavar="SEQ:CMD", help="send CMD through omcid's command "
                    "line (stock2: its FIFO pipe; ours: the ubus method cli) after the last fed frame whose recording seq "
                    "is <= SEQ (repeatable, in order) - a local write "
                    "such as vlan_injector's `meads 47 257 3 0b`; replies in the JSON's per-session \"cli\"")
    ap.add_argument("--mib-file", default="", help="a MIB template FILE instead of stock2's (e.g. a copy patched as the "
                    "tester's omcid.sh did: pon_slot / veip_layout); installed as /etc/mibs/<basename>, which --mib becomes")
    ap.add_argument("--lct", action="store_true", help="start omcid with -g1 (network.lct.ifname lct0, as our image does)")
    ap.add_argument("--debug-level", type=int, default=3, help="omcid -d (0 max .. 4 none; the init script's default 3)")
    ap.add_argument("--start-timeout", type=float, default=90.0)
    ap.add_argument("--frame-timeout", type=float, default=20.0)
    ap.add_argument("--noreply-wait", type=float, default=3.0)
    ap.add_argument("--max-silent", type=int, default=3, help="stop feeding a daemon after N consecutive requests it did "
                    "not answer (0 = never; default 3: a daemon that answers nothing would cost frame-timeout per frame)")
    ap.add_argument("--settle", type=float, default=1.0)
    ap.add_argument("--then-reset", action="store_true", help="after the feed (and any readback / mibcompare Gets): a MIB "
                    "reset and a Get of ONU data; the reset's calls are compared like any frame's, and the driver state "
                    "it leaves (the model's T-CONTs, GEM ports, table entries) between the daemons")
    ap.add_argument("--action-timeout", type=int, default=30000, help="ms sent to both daemons as `ats` through the "
                    "command line (stock2: its FIFO pipe; ours: the ubus method cli) before frame 0 (stock2's 900-ms "
                    "action wait drops answers under qemu); 0 = leave it")
    ap.add_argument("--term-timeout", type=float, default=30.0, help="seconds a daemon gets for its SIGTERM shutdown "
                    "before SIGKILL (a killed shutdown makes the teardown comparison BROKEN, not a difference)")
    ap.add_argument("--mutant", choices=sorted(MUTANTS), default="lanport", help="the fixture the --controls mutant "
                    "session runs without (lanport: a PPTP template's; committed: any template's; capability / portmap: measured useless on VEIP)")
    ap.add_argument("--frame-quiet", type=float, default=0.3, help="after each reply, wait until the driver traffic has "
                    "been quiet this long (s) before releasing the next frame: a frame's ioctls are split by time "
                    "(default 0.3; 0 = phase 1's behaviour)")
    ap.add_argument("--quiet", type=float, default=4.0, help="startup is over when the ioctl stream is quiet this long")
    ap.add_argument("--ext-vlan-state", action="store_true", help="the fake driver keeps the ext-VLAN entries "
                    "(FIO_GPE_EXT_VLAN_SET stored per index, GET answers it; opt-in, #604 2026-10-15 - every result "
                    "before it was measured without; omcidev_core.h EXT-VLAN STATE)")
    ap.add_argument("--reload", action="append", default=[], metavar="PKG.SECTION.OPTION=VALUE",
                    help="TASKS #620 (needs --ours): the CONFIG-CHANGE STEP — the UCI edit (repeatable; an empty VALUE deletes "
                    "the option) made between two copies of the feed, then a reload (--reload-via); compared with r653's "
                    "process restart (the docstring)")
    ap.add_argument("--reload-via", choices=("ubus", "sighup"), default="ubus",
                    help="how the reload is asked: `ubus call omcid reload` (stock2's /bin/ubus in the chroot; the reply is "
                    "checked) or SIGHUP (no reply)")
    ap.add_argument("--reload-only", action="store_true", help="with --reload: skip phase 2's ours-vs-stock2 comparison "
                    "(stock2's session still runs: it proves the feed)")
    ap.add_argument("--fallback", action="store_true", help="TASKS #666 (needs --ours): THE MIB BUILD FALLBACK — a template "
                    "with one refused line at the start and at a reload (the docstring); implies --reload-only's skip of "
                    "phase 2")
    ap.add_argument("--log-target", action="store_true", help="OMCID-FIX(log target fallback) (needs --ours): an unopenable log "
                    "target never stops the daemon, at the start or at a reload; it writes the default file instead and says so "
                    "once (the docstring: THE LOG TARGET); skips phase 2")
    ap.add_argument("--record-setting", action="store_true", help="W1011 (needs --ours): gpon.onu.omci_record is OBEYED — off "
                    "from the start records nothing, and a reload that switches it off stops the recording (the docstring's "
                    "THE RECORDING SETTING); skips phase 2")
    ap.add_argument("--env-opens", action="store_true", help="TASKS #732 (needs --ours and --reload): OUR omcid opens the "
                    "U-Boot env ONCE per phase — counted on qemu's strace (implies --strace; the docstring's THE ENV OPENS)")
    ap.add_argument("--strace", action="store_true", help="QEMU_STRACE=1 (to <tag>.stderr)")
    ap.add_argument("--work", default=None)
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--json", default="", help="write the whole result here")
    ap.add_argument("--selftest-args", action="store_true", help="alone: the known answers of the argument refusals (--uci's "
                    "form, its option and its --ours-argv; --ours-b's trees) and of the library each build gets; no qemu")
    a = ap.parse_args()
    if a.selftest_args:
        broken("--selftest-args is given alone (it runs no session)")
    why = check_uci_and_trees(a, gpon_onu_options())
    if why:
        broken(why)
    if a.hand_file:
        a.hand = True
    for spec in a.env:                # every session (both daemons, the controls' too) writes SH_MAP into its /fix/sh.map
        m = re.fullmatch(r"([A-Za-z0-9_]+)=([^\t\n\\]*)", spec)
        if not m:
            broken("--env %r: want NAME=VALUE (NAME letters, digits, _; VALUE without tab, newline or backslash)" % spec)
        SH_MAP["fw_printenv %s 2>&-" % m.group(1)] = "%s=%s\n" % (m.group(1), m.group(2))
    if a.in_cap and not 4 <= a.in_cap <= 1100:
        broken("--in-cap %d: want 4..1100 (the driver model's IN_CAP_MAX)" % a.in_cap)
    if a.ior:
        extra = {}
        for spec in a.ior:
            m = re.fullmatch(r"([0-9a-fA-F]+)(?:\.([0-9a-fA-F]+))?=((?:[0-9a-fA-F]{2})+)", spec)
            if not m:
                broken("--ior %r: want REQ[.IDX]=HEX (hex request, hex index, an even number of hex digits)" % spec)
            key = (int(m.group(1), 16), int(m.group(2), 16)) if m.group(2) else int(m.group(1), 16)
            extra[key] = bytes.fromhex(m.group(3))
        IOR_FIXTURES.update(extra)   # every session (both daemons, the controls' too) writes them into its /fix/ior
    if a.mib_file:
        if not os.path.isfile(a.mib_file):
            broken("--mib-file %s: no such file" % a.mib_file)
        a.mib = os.path.basename(a.mib_file)
        why = "--mib-file %s" % a.mib_file
    elif a.mib:
        why = "--mib"
    else:
        a.mib, why = template_for(a)
    print("omcid_exec_diff: MIB template %s — %s" % (a.mib, why), flush=True)
    if a.which_mib:
        return 0
    globals()["ME_MODEL"] = a.model             # attr_span's sizes (the reply-level ledger entries)

    if not IP:
        broken("no ip (iproute2) on PATH")
    try:
        image_box.precheck()                    # (the box's own binfmt entry: the host's qemu-mips magic + 34Kf; W929)
    except image_box.BoxBroken as e:
        broken("the image box: %s" % e)
    if not os.path.isfile(os.path.join(a.stock2, OMCID)):
        broken("no %s under --stock2" % OMCID)
    if not a.hand and not a.recording and not a.from_mib:
        broken("give --recording PATH, --from-mib MIB.json or --hand")
    if a.reload and not a.ours:
        broken("--reload needs --ours (the config-change step runs OUR omcid)")
    if a.env_opens and not (a.ours and a.reload):
        broken("--env-opens needs --ours and --reload (it counts the opens of the config-change step's three sessions)")
    if a.env_opens:
        a.strace = True
    a.reload_kv = [reload_spec(x) for x in a.reload]
    if a.selftest_rc2 in ("no-loop", "no-pop") and not a.ours:
        broken("--selftest-rc2 %s needs --ours" % a.selftest_rc2)
    if a.selftest_rc2 == "bad-encoder" and not (a.recording or a.from_mib):
        broken("--selftest-rc2 bad-encoder needs --recording")
    abi = None
    if a.ours:
        check_ours_elf(a.ours)
        abi = load_abi(a.abi_dir)
    if a.ours_b:
        if not a.ours:
            broken("--ours-b needs --ours (side A)")
        if a.reload or a.controls or a.selftest_rc2:
            broken("--ours-b runs neither --reload, --controls nor --selftest-rc2 (its control: --ours-b-mutant)")
        check_ours_elf(a.ours_b)
        if not os.path.isfile(OMCI_TRACE_BIN):
            broken("--ours-b renders both recordings with %s, which is missing (make -C omci-utils-ng build/mips/omci_trace)"
                   % os.path.normpath(OMCI_TRACE_BIN))
    elif a.ours_b_mutant:
        broken("--ours-b-mutant goes with --ours-b")

    global TT
    recs = []
    if a.recording or a.ours or a.from_mib:
        try:
            TT = TraceTable(a.trace_dec)
        except (OSError, ValueError) as e:
            broken("cannot load the recording's attribute table from %s (%s): no attribute value could be compared" % (a.trace_dec, e))
    work = os.path.realpath(a.work) if a.work else tempfile.mkdtemp(prefix="omxd.", dir="/tmp")
    os.makedirs(work, exist_ok=True)
    encmeta = None
    if a.from_mib and not a.hand:
        sys.path.insert(0, HERE)
        import mib2rec
        synth = os.path.join(work, "from_mib.recording.txt")
        if mib2rec.main([a.from_mib, synth, "--trace-dec", a.trace_dec]) != 0:
            broken("--from-mib %s: no session could be rebuilt (mib2rec rc 2)" % a.from_mib)
        if a.recording and not os.path.isfile(a.recording):
            broken("recording not found: %s" % a.recording)
        if a.recording:
            # the rebuilt provisioning FIRST, then the recording (text, raw or mixed) - e.g. a raw dump of PM polling taken
            # hours after the provisioning left the ring: its Gets then meet the MEs the OLT created
            seqs = lambda path: [int(m.group(1)) for m in (re.match(r"^#?(\d+) ", l) for l in open(path, errors="replace"))
                                 if m]
            if not seqs(a.recording) or max(seqs(synth)) >= min(seqs(a.recording)):
                broken("--from-mib + --recording: the recording's records must all come after the rebuilt session's "
                       "(seq %d .. vs %s ..)" % (max(seqs(synth)), min(seqs(a.recording)) if seqs(a.recording) else "none"))
            comb = os.path.join(work, "from_mib+recording.txt")
            with open(comb, "w") as f:
                f.write(open(synth).read())
                f.write(open(a.recording, errors="replace").read())
            synth = comb
        a.recording, a.snapshot, a.start = synth, a.from_mib, "first"
    if a.hand:
        frames, skipped = (hand_file_frames(a.hand_file) if a.hand_file else hand_frames()), None
        if a.then_reset:
            frames += then_reset_frames(frames)
    else:
        if not os.path.isfile(a.recording):
            broken("recording not found: %s" % a.recording)
        recs = parse_recording(a.recording)     # a RAW recording yields none here: frames_from_encoder fills them in
        frames, skipped, encmeta = frames_from_encoder(a, recs, work)
        if not recs:
            broken("no records parsed from %s" % a.recording)
        if not frames:
            broken("no feedable downstream request in %s (%s)" % (a.recording, skipped))
        CTX["patches"] = mib_patches(a.recording)
        encmeta["mib_patches"] = CTX["patches"]
        print("   the tester's MIB patches (its syslog): %s" % ("; ".join(CTX["patches"]) or "none"))
    build = Build(a.cc, os.path.join(work, "build"))
    result = {"frames_fed": len(frames), "feed_stopped_at": skipped, "encoder": encmeta, "sessions": []}
    if a.ours_b:
        try:
            phase_b(a, build, work, frames, recs, abi, result)
        finally:
            if a.json:
                json.dump(result, open(a.json, "w"), indent=1, default=str)
            if not a.keep and not a.work:
                shutil.rmtree(work, ignore_errors=True)
            else:
                print("work dir kept: %s" % work)
        print("omcid_exec_diff: %d passed, %d failed%s" % (len(PASSES), len(FAILS), (": " + "; ".join(FAILS)) if FAILS else ""))
        if not PASSES:
            broken("nothing asserted")
        return 1 if FAILS else 0
    try:
        root, res = session(a, build, work, frames, "vendor")
        result["sessions"].append(res)
        result["ioctl_log"] = ioctl_summary(root)
        print("omcid md5 %s argv %s" % (res["omcid_md5"], " ".join(res["argv"])))
        if not res["loop"]:
            print("--- last stderr ---")
            print(open(os.path.join(work, "vendor.stderr"), "rb").read()[-3000:].decode("latin-1"))
            broken("omcid never reached its receive loop (SELECT-WAIT %s, init failed %s, exit %s)"
                   % (res.get("select_wait"), res.get("init_failed"), res["exit"]))
        check("loop: omcid's receive thread waits in select() on its onu fd, its init completed, it is alive", res["loop"])
        startup = []
        for l in result["ioctl_log"]:
            if " EVENT pop=" in l:
                break
            startup.append(l)
        result["startup_ioctls"] = startup
        reqs = [l.split()[2] for l in startup if " req=" in l]
        print("startup: %d GPON ioctls before the first frame (%d distinct requests); the first %d, in order:"
              % (len(reqs), len(set(reqs)), min(len(startup), 14)))
        for l in startup[:14]:
            print("   " + l[:150])
        not_popped = [f["k"] for f in res["frames"] if not f["popped"]]
        if not_popped:
            broken("fed frame(s) never read from the event FIFO: %s" % not_popped[:10])
        check("feed: every one of %d fed frames was read through FIO_ONU_EVENT_FIFO" % len(res["frames"]),
              len(res["frames"]) == len(frames))
        # (TASKS #622: a request fed with AR clear — a Download Section inside a window — wants no answer, and gets none)
        noreply = [f for f in res["frames"] if not f["reply"] and frames[f["k"]].get("expect_reply", True)]
        ans = [f for f in res["frames"] if not frames[f["k"]].get("expect_reply", True) and f["reply"]]
        check("reply: every fed request got an answer with its TCI (%d of %d)"
              % (len(res["frames"]) - len(noreply), len(res["frames"])), not noreply and not ans,
              ", ".join("k%d tci=0x%04x" % (f["k"], f["tci"]) for f in (noreply + ans)[:8]))
        ndiff, nfixed, nattr, nmasked = compare_session(res, frames, recs, verbose=True)
        mc = res.get("mibcompare")
        if mc:
            result["vendor_mibcompare"] = mc
            print("   MIB vs the snapshot (--mibcompare, reported, not failed): %d of %d values equal, %d Gets refused; the "
                  "first differences: %s" % (mc["equal"], mc["values"], mc["failed_gets"], "; ".join(mc["differ"][:6])))
        if recs:
            dc = diff_classes(res)
            result["vendor_diff_classes"] = dc
            unexplained = sum(v for k, v in dc.items() if k.endswith("UNEXPLAINED"))
            print("   differing replies by cause: %s" % (json.dumps(dc, sort_keys=True) if dc else "none"))
            check("recording: every compared field of every reply equals the recorded reply (%d fields incl. %d attribute "
                  "values; %d values masked in the recording, not compared; %d replies differ, %d of them UNEXPLAINED by the "
                  "encoding or lib_hook)" % (nfixed, nattr, nmasked, ndiff, unexplained), ndiff == 0)
            # a value COMPARED (equal or not): a decoded attribute, or a raw recording's whole-reply row
            nval = sum(1 for f in res["frames"] for r in (f.get("cmp") or ()) if not f.get("readback") and not
                       f.get("mibcompare") and (r[0].startswith("attr") or r[0] == "bytes") and r[3] in ("=", "DIFF"))
            if nval == 0:
                broken("no attribute value was compared (the recording prints none for these MEs, or the table did not load)")
        mres = mroot = None
        if a.controls:
            ctl = [{"tci": 0x2001, "label": "good Get ONU2-G (positive control)", "expect_reply": True,
                    "frame": baseline(0x2001, 9, 257, 0, struct.pack(">H", 0x4000))},
                   {"tci": 0x2002, "label": "bad MIC Get ONU2-G", "expect_reply": False,
                    "frame": baseline(0x2002, 9, 257, 0, struct.pack(">H", 0x4000), bad_mic=True)},
                   {"tci": 0x2003, "label": "AK set (a response, must be dropped)", "expect_reply": False,
                    "frame": bytes([0x20, 0x03, 0x60 | 9, 0x0A, 0x01, 0x01, 0, 0]) + b"\x40\x00".ljust(32, b"\0") + b"\0\0\0\x28" + b"\0" * 4},
                   {"tci": 0x2004, "label": "Get on unknown ME class 999", "expect_reply": True,
                    "frame": baseline(0x2004, 9, 999, 0, struct.pack(">H", 0x8000))},
                   {"tci": 0x2005, "label": "good Get ONU2-G after the controls (still alive)", "expect_reply": True,
                    "frame": baseline(0x2005, 9, 257, 0, struct.pack(">H", 0x4000))}]
            a_ms, a.max_silent = a.max_silent, 0      # the controls expect silence on purpose
            croot, cres = session(a, build, work, ctl, "controls")
            a.max_silent = a_ms
            result["sessions"].append(cres)
            for f, c in zip(cres["frames"], ctl):
                d = decode(bytes.fromhex(f["reply"])) if f["reply"] else None
                f["decoded"] = {k: (v.hex() if isinstance(v, bytes) else v) for k, v in (d or {}).items() if k != "_msg"}
                print("   control %-48s reply=%s" % (c["label"], (f["reply"] or "none")[:96]))
            got = [bool(f["reply"]) for f in cres["frames"]]
            check("control: a good Get is answered (positive control)", got[:1] == [True])
            # MEASURED facts about stock2's omcid, recorded (not asserted: the harness has no prior for them)
            result["control_bad_mic_answered"] = got[1] if len(got) > 1 else None
            result["control_ak_answered"] = got[2] if len(got) > 2 else None
            result["control_unknown_me_reply"] = cres["frames"][3]["decoded"] if len(got) > 3 else None
            check("control: omcid still answers after the controls", len(got) == 5 and got[4])
            if recs or a.ours:
                # MUTATION control (METHOD 17: the comparison must be able to FAIL): the same feed with the LAN port 0
                # fixture removed - stock2's omcid then leaves ME 11 out of the MIB upload (README O9), which the recording
                # contradicts. Zero differences here = a comparison that cannot see a difference.
                drop = MUTANTS[a.mutant]
                if isinstance(drop[0], dict):          # an environment override (the U-Boot env map), fixtures intact
                    mut = dict(IOR_FIXTURES, **drop[0])
                else:                                   # a typed-read fixture removed
                    mut = {k: v for k, v in IOR_FIXTURES.items() if k != drop[0]}
                mroot, mres = session(a, build, work, frames, "mutant", fixtures=mut)
                result["sessions"].append(mres)
                result["mutant"] = "%s: %s" % (a.mutant, drop[1])
                print("   mutant: %s - %s" % (a.mutant, drop[1]))
                if recs:
                    # the mutant must change the VERDICT, not merely differ: a recording the unmutated run already
                    # differs on would pass "mdiff > 0" vacuously (phase 3, 2026-10-14: anime4000 VEIP, 19 = 19). So:
                    # the frames whose comparison with the recording FAILS in the mutant and PASSES unmutated
                    mdiff = compare_session(mres, frames, recs, verbose=False)[0] if mres["loop"] else 0
                    bad_v = {f["k"] for f in res["frames"] if f.get("cmp") and not f.get("mibcompare") and any(r[3] == "DIFF" for r in f["cmp"])}
                    bad_m = {f["k"] for f in mres["frames"] if f.get("cmp") and not f.get("mibcompare") and any(r[3] == "DIFF" for r in f["cmp"])}
                    # ... or a DIFF row whose value moved (a reply the recording already contradicts - a lib_hook rule
                    # rewrote it - still shows the mutant's change in the compared field)
                    rows_of = lambda r_: {(f["k"], x[0], str(x[1])) for f in r_["frames"] if f.get("cmp") and not
                                          f.get("mibcompare") for x in f["cmp"] if x[3] == "DIFF"}
                    moved = rows_of(mres) - rows_of(res)
                    check("control: the mutated fixture set (%s) makes the comparison with the recording CHANGE (%d replies "
                          "the unmutated run matches now differ; %d differing fields changed value; %d differ in all, %d "
                          "unmutated)" % (a.mutant, len(bad_m - bad_v), len(moved), mdiff, len(bad_v)),
                          len(bad_m - bad_v) > 0 or len(moved) > 0)
        if a.ours and not ((a.reload and a.reload_only) or a.fallback or a.record_setting or a.log_target):
            phase2(a, build, work, frames, recs, abi, result, root, res, mroot, mres)
        if a.ours and a.reload:
            phase_reload(a, build, work, frames, abi, result)
        if a.ours and a.env_opens:
            phase_env_opens(a, work, result)
        if a.ours and a.fallback:
            phase_fallback(a, build, work, frames, abi, result)
        if a.ours and a.record_setting:
            phase_record(a, build, work, frames, abi, result)
        if a.ours and a.log_target:
            phase_log_target(a, build, work, frames, abi, result)
    finally:
        if a.json:
            json.dump(result, open(a.json, "w"), indent=1, default=str)
        if not a.keep and not a.work:
            shutil.rmtree(work, ignore_errors=True)
        else:
            print("work dir kept: %s" % work)
    print("omcid_exec_diff: %d passed, %d failed%s" % (len(PASSES), len(FAILS), (": " + "; ".join(FAILS)) if FAILS else ""))
    if not PASSES:
        broken("nothing asserted")
    return 1 if FAILS else 0


def phase2(a, build, work, frames, recs, abi, result, vroot, vres, mroot, mres):
    """OUR omcid on the same feed, then the comparator (xdiff) against stock2's run; with --controls the comparator's own
    controls: stock2 vs a second stock2 run must agree (it CAN pass), stock2 vs the mutant must differ (it CAN fail)"""
    sab = {"no-loop": "no-onu-dev", "no-pop": "no-release"}.get(a.selftest_rc2)
    # TASKS #632 N2.4: --uci on OUR side
    uci = list(a.uci or [])
    if uci:
        print("--- OUR side's gpon.onu edits: %s" % " ".join(uci))

    def prep(root):
        for kv in uci:
            k, _, v = kv.partition("=")
            uci_set(root.p("etc/config/gpon"), "onu", k, v)
    oroot, ores = session(a, build, work, frames, "ours", ours=a.ours, sabotage=sab, prep=prep)
    result["sessions"].append(ores)
    print("=== PHASE 2: OUR omcid %s (md5 %s), argv %s" % (a.ours, ores["omcid_md5"], " ".join(ores["argv"])))
    print("   its persona library: %s" % (ores["library"],))
    log = oroot.read("out/ioctl.log")
    ores["backend"] = WRAP_MARKER in log    # omcidev_wrap logs BACKEND at the daemon's first GPON open
    bad, ncase = teardown_ledger_selftest()
    if bad:
        broken("the teardown ledger's own controls fail: %s" % "; ".join(bad))
    print("   the teardown ledger's controls: %d of %d right (an undeclared teardown difference still fails)" % (ncase, ncase))
    ledger = ledger_new()
    xd = xdiff(vres, vroot, ores, oroot, frames, abi, "stock2", "ours", ledger=ledger)
    result["xdiff"] = xd
    result["ledger"] = ledger
    raw = xd["startup_raw"]
    print("--- the EXPECTED-DIFFERENCE ledger (stock2 vs ours; the verdicts below are WITH it):")
    print("   raw startup: %d vs %d calls, %s; with the ledger: %s" % (raw["n_a"], raw["n_b"],
          "equal" if raw["equal"] else "%d+%d calls one-sided" % (sum(c for _, c in raw["only_a"]),
                                                                sum(c for _, c in raw["only_b"])),
          "equal" if xd["startup"]["equal"] else "DIFFERENT"))
    for e in EXPECTED:
        if e["kind"] == "fix":
            fx = ledger["fix"].get(e["id"], {})
            print("   %-24s fix   %s: stock2 %s / ours %s (expected %d / 0) -> %s" % (e["id"], e["cause"][:60], fx.get("stock2"),
                  fx.get("ours"), e["count"], "LEDGERED" if fx.get("occurred") else "ABSENT - the ledger no longer holds"))
        elif e["kind"] == "table":
            fx = ledger["fix"].get(e["id"])
            print("   %-24s %-5s %s: %s" % (e["id"], e["kind"], e["cause"][:60], "the table was not read differently" if not fx
                  else "%d of %d differing table reads ledgered (%d replies) -> %s" % (fx["ledgered"], fx["groups"],
                  ledger["hits"][e["id"]], "LEDGERED" if fx["occurred"] else "ABSENT - the ledger no longer holds")))
        elif e["kind"] == "teardown-fix" and e["id"] not in ledger["fix"]:
            print("   %-24s tdfix %s: neither side makes it in this run (not asserted)" % (e["id"], e["cause"][:60]))
        elif e["kind"] == "teardown-fix":
            fx = ledger["fix"].get(e["id"], {})
            print("   %-24s tdfix %s: stock2 %s / ours %s in the teardown (expected %d / 0) -> %s" % (
                  e["id"], e["cause"][:60], fx.get("stock2"), fx.get("ours"), e["count"],
                  "LEDGERED" if fx.get("occurred") else "ABSENT - the ledger no longer holds"))
        elif e["kind"] == "start-extra":
            fx = ledger["fix"].get(e["id"], {})
            print("   %-24s start %s: stock2 %s / ours %s in the startup (expected 0 / %d) -> %s" % (
                  e["id"], e["cause"][:60], fx.get("stock2"), fx.get("ours"), e["count"],
                  "LEDGERED" if fx.get("occurred") else "ABSENT - the ledger no longer holds"))
        elif e["kind"] == "exit-extra":
            fx = ledger["fix"].get(e["id"], {})
            print("   %-24s exit  %s: stock2 %s / ours %s at the end of the teardown (expected 0 / %d) -> %s" % (
                  e["id"], e["cause"][:60], fx.get("stock2"), fx.get("ours"), e["count"],
                  "LEDGERED" if fx.get("occurred") else "ABSENT - the ledger no longer holds"))
        elif e["kind"] == "periodic":
            pt = ledger.get("periodic_totals", {})
            print("   %-24s %-5s %s: %d call(s) out of the per-frame lists; run totals stock2 / ours: %s" % (
                  e["id"], e["kind"], e["cause"][:60], ledger["hits"][e["id"]], ", ".join(
                      "%s %d/%d" % (n, pt.get("stock2", {}).get(n, 0), pt.get("ours", {}).get(n, 0)) for n in e["names"]
                      if pt.get("stock2", {}).get(n) or pt.get("ours", {}).get(n))))
        else:
            print("   %-24s %-5s %s: %d call(s) %s" % (e["id"], e["kind"], e["cause"][:60], ledger["hits"][e["id"]],
                  "masked" if e["kind"] == "noise" else "dropped (stock2's side)"))
    print("   ours: exit %s, BACKEND %s, SELECT-WAIT %s, loop %s, stopped: %s" % (ores["exit"], ores["backend"],
          ores.get("select_wait"), ores["loop"], ores["stopped"]))
    if a.controls:
        phase2_controls(a, build, work, frames, abi, result, vroot, vres, mroot, mres)
    if not ores["backend"]:
        print("--- ours syslog (tail) ---\n" + tail(os.path.join(work, "ours.syslog")))
        broken("OUR omcid never opened a GPON device through omcidev_wrap (no BACKEND line in its ioctl.log): either it "
               "failed before omci_ctx_open, or the --wrap did not take - nothing of its driver traffic was observed")
    if not ores["loop"]:
        print("--- ours syslog (tail) ---\n" + tail(os.path.join(work, "ours.syslog")))
        print("--- ours stderr (tail) ---\n" + tail(os.path.join(work, "ours.stderr"), 1500))
        broken("OUR omcid never reached its receive loop (SELECT-WAIT %s, exit %s) - the startup diff above is where it "
               "stopped" % (ores.get("select_wait"), ores["exit"]))
    popped = [f for f in ores["frames"] if f["popped"]]
    if not popped:
        print("--- ours syslog (tail) ---\n" + tail(os.path.join(work, "ours.syslog")))
        broken("OUR omcid reached its loop but consumed NO frame of the feed (stopped: %s; its GPON fds: %s)"
               % (ores["stopped"], "; ".join(xd["opens"]["ours"]) or "none"))
    check("ours: fed every frame stock2 was fed (%d of %d%s)" % (len(ores["frames"]), len(frames),
          "; stopped: " + ores["stopped"] if ores["stopped"] else ""), len(ores["frames"]) == len(frames))
    noreply = [f for f in ores["frames"] if not f["reply"] and frames[f["k"]].get("expect_reply", True)]
    ans = [f for f in ores["frames"] if not frames[f["k"]].get("expect_reply", True) and f["reply"]]
    check("ours: every fed request got an answer with its TCI (%d of %d)" % (len(ores["frames"]) - len(noreply),
          len(ores["frames"])), not noreply and not ans,
          ", ".join("k%d tci=0x%04x" % (f["k"], f["tci"]) for f in (noreply + ans)[:8]))
    faults = [l for l in log.decode("latin-1").splitlines() if " FAULT" in l]
    if faults:
        print("   the driver model met %d FAULTed copies on ours's side (a pointer the daemon handed it is not mapped); "
              "the first: %s" % (len(faults), faults[0][:170]))
    absent = [k for k, v in ledger["fix"].items() if not v["occurred"]]
    check("ours vs stock2: every ledgered FIX difference occurs exactly as ledgered (%s)" % ", ".join(
          "%s %s" % (k, "ok" if v["occurred"] else "ABSENT") for k, v in ledger["fix"].items()), not absent)
    # (W1440 XD: a failing clause NAMES what is left after the ledger — the one-sided calls per side, the requests whose calls
    #  agree but whose order does not — so the verdict line alone says what to look at)
    st = xd["startup"]
    residual = "; ".join(["only in %s: %s" % (side, ", ".join("%dx %s" % (c, k[:140]) for k, c in lst[:6]) +
                                               (" (+%d more)" % (len(lst) - 6) if len(lst) > 6 else ""))
                          for side, lst in (("stock2", st["only_a"]), ("ours", st["only_b"])) if lst] +
                         (["same calls, other order: " + ", ".join(st["order_differs"][:6])] if st["order_differs"] else []))
    check("ours vs stock2: the startup GPON ioctl streams agree with the expected-difference ledger (normalised; %d vs %d "
          "calls)" % (st["n_a"], st["n_b"]), st["equal"], residual)
    other = [r for r in xd["frames"] if not r["reply_equal"]]
    check("ours vs stock2: every reply agrees byte for byte outside volatile attributes (%d of %d frames differ)"
          % (len(other), len(frames)), not other)
    check("ours vs stock2: every frame triggered the same GPON ioctls (%d frames differ)" % xd["ioctl_diffs"],
           xd["ioctl_diffs"] == 0)
    if recs:
        # stock2's own differences from the recording (its environment / config / lib_hook classes) are not ours to
        # answer for: the check is that ours differs from the recording ONLY where stock2 does
        bad_v = {f["k"] for f in vres["frames"] if f.get("cmp") and not f.get("mibcompare") and any(r[3] == "DIFF" for r in f["cmp"])}
        ndiff, nfixed, nattr, nmasked = compare_session(ores, frames, recs, verbose=False)
        bad_o = {f["k"] for f in ores["frames"] if f.get("cmp") and not f.get("mibcompare") and any(r[3] == "DIFF" for r in f["cmp"])}
        mc = ores.get("mibcompare")
        if mc:
            result["ours_mibcompare"] = mc
            print("   ours's MIB vs the snapshot (--mibcompare): %d of %d values equal, %d Gets refused (stock2's: %s)"
                  % (mc["equal"], mc["values"], mc["failed_gets"], "%d of %d, %d refused" % (
                      vres["mibcompare"]["equal"], vres["mibcompare"]["values"], vres["mibcompare"]["failed_gets"])
                      if vres.get("mibcompare") else "-"))
        # a reply where ours differs from stock2 by a LEDGERED expected difference (an OMCID-FIX answer) differs from a
        # recording of the other answer by design: counted, named, not a failure (2026-10-17, onug-logical-*: a recording
        # made by stock2 / an earlier omcid of ours holds the refusal)
        led = {r["k"] for r in xd.get("frames", []) if r.get("reply_ledgered")}
        if (bad_o - bad_v) & led:
            print("   ours vs the recording: %d reply(ies) differ by a ledgered expected difference: %s"
                  % (len((bad_o - bad_v) & led), ", ".join("k%d" % k for k in sorted((bad_o - bad_v) & led)[:8])))
        check("ours vs the recording: ours differs from it only where stock2 does or the ledger says (%d fields; %d replies "
              "differ, %d of them where stock2's do not and no ledger entry does)" % (nfixed, ndiff, len(bad_o - bad_v - led)),
              not (bad_o - bad_v - led) and nfixed > 0)
    print("   env writes: stock2 %s (its execlp finds no fw_setenv here unless through a shell) / ours %s; ours's olt_type store "
          "%r" % (vres.get("env_writes"), ores.get("env_writes"), ores.get("olt_type_file")))
    check_env_writes("ours", ores)
    # W906 F16: the values are the replies' (ME 7, ONU-G, ME 65530 above, equal to stock2's popen answers); this is the HOW
    check("ours: the U-Boot env read in process — no fw_printenv child (stock2 popen'd it %d time(s), ours %d)"
          % (vres.get("env_reads", 0), ores.get("env_reads", 0)), ores.get("env_reads", 0) == 0)
    td = xd["teardown"]
    if td["killed"]:
        broken("the SIGTERM shutdown of %s did not finish in --term-timeout %gs: no teardown to compare"
               % (", ".join(td["killed"]), a.term_timeout))
    check("ours vs stock2: the SIGTERM teardown issues the same GPON calls (normalised; %d vs %d calls)"
           % (td["n_a"], td["n_b"]), td["equal"])
    for key, what in (("state_pop", "at the last pop"), ("state_close", "after the shutdown")):
        st = xd[key]
        check(
            "ours vs stock2: the driver state %s is the same (the model's T-CONTs / GEM ports / table entries; %d vs %d "
            "lines)" % (what, st["n_a"], st["n_b"]), st["present"] and st["equal"], "" if st["present"] else "a dump is missing")


def env_writes_of(root, usock_cmds=()):
    """the U-Boot env writes a session's daemon attempted: [(name, value)] from the stub log's `[argv0:fw_setenv]` lines,
    stock2's `/bin/sh -c "fw_setenv …"` lines, and the usock root shell's commands"""
    out = []
    for l in root.read("out/stublog").decode("latin-1").splitlines():
        w = re.findall(r"\[([^\]]*)\]", l)
        if w[:1] == ["argv0:fw_setenv"]:
            out.append((w[1] if len(w) > 1 else "", " ".join(w[2:])))
        elif "fw_setenv" in l:
            m = re.search(r"fw_setenv\s+(\S+)\s*(.*)", " ".join(w) or l)
            out.append((m.group(1), m.group(2).strip()) if m else ("?", l))
    for c in usock_cmds or ():
        m = re.search(r"fw_setenv\s+(\S+)\s*(.*)", c if isinstance(c, str) else str(c))
        if m:
            out.append((m.group(1), m.group(2).strip()))
    return out


def env_reads_of(root):
    """the fw_printenv CHILDREN a session's daemon ran: OUR omcid's `[argv0:fw_printenv]` stub lines, stock2's
    `/bin/sh -c "fw_printenv …"` lines (W906 F16: ours reads the env in process since — 0)"""
    n = 0
    for l in root.read("out/stublog").decode("latin-1").splitlines():
        w = re.findall(r"\[([^\]]*)\]", l)
        if w[:1] == ["argv0:fw_printenv"] or (not (w[:1] and w[0].startswith("argv0:")) and "fw_printenv" in l):
            n += 1
    return n


# the env writes OUR omcid may make: NONE since TASKS #632 (b) (OMCID-FIX(o7 latch not in the env): the O7 latch is
# /etc/omci-ng/ploam_emergency_stop_state; N2.0 (d) moved olt_type to /etc/omci-ng/olt_type) — every write fails the run.
ENV_WRITES_ALLOWED = ()


def check_env_writes(tag, res):
    w = res.get("env_writes") or []
    bad = [x for x in w if x[0] not in ENV_WRITES_ALLOWED]
    check("%s: no U-Boot env write by an OLT session (%d fw_setenv: %s; olt_type store %s, O7 latch %s) — OMCID-FIX(olt "
          "type not in the env), OMCID-FIX(o7 latch not in the env)" % (tag, len(w), ", ".join("%s=%s" % x for x in w[:4]) or
                                                                      "none", repr(res.get("olt_type_file")),
                                                                      repr(res.get("estop_file"))), not bad)


def phase2_controls(a, build, work, frames, abi, result, vroot, vres, mroot, mres):
    """the comparator's OWN controls (run before any rc-2 exit about ours, so they run whatever ours did)"""
    print("=== PHASE 2 CONTROLS (the comparator itself)")
    v2root, v2res = session(a, build, work, frames, "vendor2")
    result["sessions"].append(v2res)
    x2 = xdiff(vres, vroot, v2res, v2root, frames, abi, "stock2", "stock2b", verbose=True)
    result["xdiff_control_pass"] = x2
    check("control (can PASS): stock2 vs a second stock2 run - startup streams agree, 0 replies differ, 0 frames' "
          "ioctls differ (%d calls; %d/%d/%d)" % (x2["startup"]["n_a"], not x2["startup"]["equal"], x2["reply_diffs"],
                                                 x2["ioctl_diffs"]),
          v2res["loop"] and x2["startup"]["equal"] and x2["reply_diffs"] == 0 and x2["ioctl_diffs"] == 0)
    if mres is not None and mres["loop"]:
        xm = xdiff(vres, vroot, mres, mroot, frames, abi, "stock2", "mutant", verbose=True, show=6)
        result["xdiff_control_fail"] = xm
        check("control (can FAIL): stock2 vs the mutant (%s) - the comparator sees the difference (startup, replies "
              "or frames' ioctls; %d only-in-stock2 calls, %d replies differ)" % (a.mutant, sum(c for _, c in xm["startup"]["only_a"]),
                                                                      xm["reply_diffs"]),
              not xm["startup"]["equal"] or xm["reply_diffs"] > 0 or xm["ioctl_diffs"] > 0)
    else:
        check("control (can FAIL): the mutant session reached its loop", False)


# ------------------------------------------------------------------ TASKS #632 N2.0: --ours-b, two builds of OUR omcid
# DESIGN_N2_POLICY_STAGE.md §3.1 item 2: twin runs of TWO builds of our omcid on one feed. Side A = --ours (the reference
# build), side B = --ours-b (the build under test), each with --uci's gpon.onu edits. Compared, A vs B with NO ledger: the
# start-up GPON ioctl stream, every reply byte for byte, every frame's ioctls, the SIGTERM teardown, the driver state, the OMCI
# ring (/var/run/omci-ng/trace of a build before N2.6: every record but its clock) and omci_trace's renderings of the two
# recordings, what each side counted (omci_stats.json, clock-valued keys 0), the end MIB (`mda` through the command line after
# the last frame: the method `cli` since W914), the env writes and the olt_type store. (The rule sets, the cfg / stats pages a
# pinned omci_ngd --prepare published and the N2.1-N2.5 ledgers went with the rules engine and the policy stage, TASKS #672;
# W1011.)
def side_uci(a, root):
    """--uci OPTION=VALUE edits of /etc/config/gpon section onu (TASKS #632 N2.3, W821), one side's, before its daemon starts"""
    for kv in getattr(a, "uci", None) or []:
        k, _, v = kv.partition("=")
        uci_set(root.p("etc/config/gpon"), "onu", k, v)


def _omci_log():
    """src/common/omci_log.py (TASKS #632 N2.6: both recording formats)"""
    p = os.path.join(os.path.dirname(os.path.dirname(HERE)), "src", "common")
    if p not in sys.path:
        sys.path.insert(0, p)
    import omci_log
    return omci_log


def _trc_cmp():
    """tools/trace_render_cmp.py (TASKS #632 N2.6)"""
    import trace_render_cmp
    return trace_render_cmp


def recording_novolatile(src, dst):
    """a copy of a recording (either format) whose upstream answers' VOLATILE attribute bytes (volatile_spans: SysUpTime — the
    replies' own rule; two daemons started at different times answer different uptimes) are zeroed, the before-image's too;
    returns the number of records touched"""
    rg = _omci_log().read_recording(src)
    b = bytearray(open(src, "rb").read())
    n = 0
    for r in (rg[1] if rg else []):
        if r["dir"] != 1:
            continue
        for key, base in (("full", r["off"]), ("before", r["off"] + r["len"])) if r.get("fmt") == 3 else (("msg", r["off"]),):
            m = r.get(key)
            if not m:
                continue
            if key == "msg":
                m = m[:min(r["len"], 48)]
            try:
                spans = volatile_spans(bytes(m))
            except Exception:            # an extended message or a 48-byte window of one: no layout, nothing zeroed
                spans = []
            for a_, e_ in spans:
                e_ = min(e_, len(m))
                if a_ < e_:
                    b[base + a_:base + e_] = bytes(e_ - a_)
                    n += 1
    open(dst, "wb").write(bytes(b))
    return n


def section_norm(sec):
    """an `omci_stats` section as OUR omcid renders it (a dict), its clock-valued keys 0 and `refused` None (until W975 hub.py's
    omci_section_norm, deleted with the hook tests' page reader)"""
    if not isinstance(sec, dict):
        return None
    s_ = json.loads(json.dumps(sec))
    s_.get("page", {})["created_s"] = 0
    for k in ("down", "up"):
        if isinstance(s_.get(k), dict):
            s_[k]["last_s"] = 0
    if isinstance(s_.get("mib"), dict):
        s_["mib"]["last_reset_s"] = s_["mib"]["last_upload_s"] = 0
    for e in s_.get("last_errors") or []:
        e["clock_s"] = 0
    s_["refused"] = None
    return s_


def doc_section(root):
    """omcid's own omci_stats.json `omci_stats` section, clock-valued keys 0 (None: no document / not omcid's shape)"""
    try:
        doc = json.load(open(root.p("var/run/omci-ng/omci_stats.json")))
    except (OSError, ValueError):
        return None
    return section_norm(doc.get("omci_stats")) if isinstance(doc, dict) else None


MDA_VOLATILE = re.compile(r"(?i)^\s*\d+\s+(SysUpTime)\s")   # VOLATILE's attributes, by the dump's label


def mda_norm(text):
    """the `mda` dump as lines (a pipe reply: per attribute a header `<n> <label> <size> <type> <flags>`, then its value
    lines until the `----` separator); the value lines of a VOLATILE attribute (SysUpTime: VOLATILE, the replies' rule)
    print as <volatile>"""
    if text is None:
        return None
    out, mask = [], False
    for l in text.splitlines():
        if l.startswith("----"):
            mask = False
            out.append(l)
        elif MDA_VOLATILE.match(l):
            mask = True
            out.append(l)
        else:
            out.append("   <volatile>" if mask else l)
    return out


def twin_diff(name, la, lb, show=6):
    """-> (equal, first differences) of two line lists / values"""
    if la == lb:
        return True, []
    if isinstance(la, list) and isinstance(lb, list):
        d = [l for l in difflib.unified_diff(la, lb, "A", "B", n=0, lineterm="") if not l.startswith(("---", "+++"))]
        return False, d[:show * 2]
    return False, ["A: %s" % str(la)[:300], "B: %s" % str(lb)[:300]]


def phase_b(a, build, work, frames, recs, abi, result):
    """the A/B twin runs (see the block comment above); rc via check()"""
    print("=== OURS-B (TASKS #632 N2.0): A = %s, B = %s%s" % (a.ours, a.ours_b,
                                                               (", B mutant " + a.ours_b_mutant) if a.ours_b_mutant else ""))
    last = len(frames) - 1

    def mda_step(root, pr, res):
        res["end_mib"] = cli_send(root, "mda", a.frame_quiet)

    sides = {}
    for tag, elf, mut in (("ours_a", a.ours, ""), ("ours_b", a.ours_b, a.ours_b_mutant)):
        def prep(root):
            side_uci(a, root)
        saved = a.ours_mutant
        a.ours_mutant = mut
        try:
            root, res = session(a, build, work, frames, tag, ours=elf, prep=prep, steps=[(last, mda_step)])
        finally:
            a.ours_mutant = saved
        res["backend"] = WRAP_MARKER in root.read("out/ioctl.log")
        res["stats"] = doc_section(root)       # (W832: what the side counted — its OWN omci_stats.json, clock-valued keys 0)
        result["sessions"].append(res)
        sides[tag] = (root, res)
        print("   %s: md5 %s, exit %s, loop %s, BACKEND %s, stopped %s; env writes %s; fw_printenv children %s; olt_type "
              "store %r" % (tag, res["omcid_md5"], res["exit"], res["loop"], res["backend"], res["stopped"],
                            res.get("env_writes"), res.get("env_reads"), res.get("olt_type_file")))
        print("   %s: its persona library %s" % (tag, res["library"]))
    (ra, xa), (rb, xb) = sides["ours_a"], sides["ours_b"]
    for tag, (root, res) in sides.items():
        if not res["backend"]:
            broken("%s never opened a GPON device through omcidev_wrap (no BACKEND line)" % tag)
        if not res["loop"]:
            print("--- %s syslog (tail) ---\n%s" % (tag, tail(os.path.join(work, tag + ".syslog"))))
            broken("%s never reached its receive loop (SELECT-WAIT %s, exit %s)" % (tag, res.get("select_wait"), res["exit"]))
        if not any(f["popped"] for f in res["frames"]):
            broken("%s reached its loop but consumed NO frame of the feed" % tag)
    xd = xdiff(xa, ra, xb, rb, frames, abi, "ours_a", "ours_b", verbose=True)
    result["xdiff_b"] = xd
    for tag, (root, res) in sides.items():
        check("%s: fed every frame (%d of %d%s)" % (tag, len(res["frames"]), len(frames),
              "; stopped: " + res["stopped"] if res["stopped"] else ""), len(res["frames"]) == len(frames))
        check_env_writes(tag, res)
    check("A vs B: the startup GPON ioctl streams are equal (normalised; %d vs %d calls)"
          % (xd["startup"]["n_a"], xd["startup"]["n_b"]), xd["startup"]["equal"])
    check("A vs B: every reply is byte-equal outside volatile attributes (%d of %d frames differ)"
          % (xd["reply_diffs"], len(frames)), xd["reply_diffs"] == 0)
    check("A vs B: every frame triggered the same GPON ioctls (%d frames differ)" % xd["ioctl_diffs"], xd["ioctl_diffs"] == 0)
    td = xd["teardown"]
    if td["killed"]:
        broken("the SIGTERM shutdown of %s did not finish: no teardown to compare" % ", ".join(td["killed"]))
    check("A vs B: the SIGTERM teardown issues the same GPON calls (%d vs %d)" % (td["n_a"], td["n_b"]), td["equal"])
    for key, what in (("state_pop", "at the last pop"), ("state_close", "after the shutdown")):
        st = xd[key]
        check("A vs B: the driver state %s is the same (%d vs %d lines)" % (what, st["n_a"], st["n_b"]),
              st["present"] and st["equal"], "" if st["present"] else "a dump is missing")
    for key, what, fa, fb in (("stats", "what each side counted (omci_stats.json's counters but clocks — TASKS #632 W832)",
                               xa["stats"], xb["stats"]),
                              ("end_mib", "the end MIB (`mda` after the last frame)", mda_norm(xa.get("end_mib")),
                               mda_norm(xb.get("end_mib"))),
                              ("olt_type", "the olt_type store", xa.get("olt_type_file"), xb.get("olt_type_file"))):
        eq, d = twin_diff(key, fa, fb)
        result.setdefault("twin", {})[key] = {"equal": eq, "first": d}
        if key == "end_mib" and (fa is None or fb is None):
            broken("the end MIB (`mda` through the command line) was not read on %s" % ("A" if fa is None else "B"))
        check("A vs B: %s is equal (%s)" % (what, ("%d lines" % len(fa)) if isinstance(fa, list) else
                                             ("absent on both" if fa is None else "present")), eq,
              "; ".join(d)[:400])
        for l in d:
            print("      " + l[:200])
    # TASKS #632 N2.6 (W826): the two recordings OUR omcid kept (var/run/omci-ng/omci.log) — omci_trace must render B's exactly as
    # A's, but the declared differences (tools/trace_render_cmp.py D1-D5): the clocks-out renderings of one format.
    pa_, pb_ = _omci_log().recording_of(ra.R), _omci_log().recording_of(rb.R)
    if pa_ and pb_:
        tb = OMCI_TRACE_BIN
        # both daemons answered their own SysUpTime: zeroed in copies of both recordings (the replies' volatile rule)
        na_ = recording_novolatile(pa_, os.path.join(work, "rend_a." + os.path.basename(pa_)))
        nb_ = recording_novolatile(pb_, os.path.join(work, "rend_b." + os.path.basename(pb_)))
        ok_r, rep_r = _trc_cmp().compare(tb, shutil.which("qemu-mips-static") or "",
                                         os.path.join(work, "rend_a." + os.path.basename(pa_)),
                                         os.path.join(work, "rend_b." + os.path.basename(pb_)))
        rep_r["volatile_zeroed"] = [na_, nb_]
        result.setdefault("twin", {})["renderings"] = {"equal": ok_r, "report": {k: v for k, v in rep_r.items() if k != "diffs"},
                                                      "first": [list(map(str, d)) for d in rep_r["diffs"][:6]]}
        check("A vs B: omci_trace renders B's recording (%s) as A's (%s), every mode and its --mask, but the declared "
              "differences (%s records in common; SysUpTime zeroed in %d / %d)"
              % (os.path.basename(pb_), os.path.basename(pa_), rep_r.get("common"), na_, nb_),
              ok_r, rep_r["broken"] or "; ".join("%s seq %s" % (d[0], d[1]) for d in rep_r["diffs"][:6]))


# ------------------------------------------------------------------ TASKS #620: the config-change step
# The calls the in-process re-registration (rl: the reload stream) and r653's process restart (rl_old's SIGTERM teardown +
# rl_new's start-up) do NOT share, each with its cause. `side` = the side the call is on; `key` = a regex on the normalised
# call (norm_line). The verdict: every one-sided call matches an entry, and every entry occurs.
RELOAD_LEDGER = [
    {"id": "line-cycle", "side": "reload", "key": r"^onu FIO_ONU_LINE_ENABLE_(GET|SET) ",
     "cause": "the PON line cycle is omcid's own now (omcid_reload.c omcid_rereg_run: GET, SET 0 + read-back, SET 1 + "
              "read-back, then omci_api_start's GET); r653 cycled it from config_onu through the driver CLI (`onules`), "
              "outside omcid's fds — DEVIATIONS §G in-process re-registration"},
    {"id": "host-link-exit", "side": "restart", "key": r"^onu FIO_LAN_PORT_ENABLE len=4 in=00000000$",
     "cause": "the old process's EXIT switches the host link's LAN port back on after ME 11's shutdown cleared it "
              "(OMCID-FIX(host link at exit), shutdown_daemon); in-process there is no exit — the rebuilt ME 11 enables it"},
]


def reload_spec(x):
    """PKG.SECTION.OPTION=VALUE -> (pkg, section, option, value)"""
    m = re.fullmatch(r"([a-z0-9_]+)\.([A-Za-z0-9_]+)\.([A-Za-z0-9_]+)=(.*)", x)
    if not m:
        broken("--reload %r: want PKG.SECTION.OPTION=VALUE (a named section)" % x)
    if "'" in m.group(4) or "\n" in m.group(4):
        broken("--reload %r: a value with a quote or a newline is not supported" % x)
    return m.groups()


def uci_set(path, section, option, value):
    """set (or, value '', delete) `option` in the NAMED section of a UCI file — as `uci set` + `uci commit` leave it"""
    lines = open(path).read().split("\n")
    sec = None
    start = None
    for i, l in enumerate(lines):
        m = re.match(r"^\s*config\s+\S+\s+['\"]?([^'\"\s]+)['\"]?\s*$", l)
        if m:
            sec = m.group(1)
            if sec == section:
                start = i
            continue
        if sec == section and re.match(r"^\s*option\s+%s\s" % re.escape(option), l):
            if value == "":
                del lines[i]
            else:
                lines[i] = "\toption %s '%s'" % (option, value)
            break
    else:
        if start is None:
            broken("--reload: no section %r in %s" % (section, path))
        if value != "":
            lines.insert(start + 1, "\toption %s '%s'" % (option, value))
    open(path, "w").write("\n".join(lines))


class StreamRoot:
    """a stand-in Root for xdiff: its ioctl.log is a given list of driver calls (no pop), so startup_of() reads them as
    the 'start-up' of the comparison"""
    def __init__(self, lines):
        self.lines = lines

    def read(self, rel):
        return ("\n".join(self.lines) + "\n").encode("latin-1") if rel == "out/ioctl.log" else b""


def doc_of(root):
    """omcid.json's "omcid" section (STATUS_SCHEMA §24) with the envelope's pid as "_pid"; None while it is absent or torn"""
    try:
        d = json.loads(root.read("var/run/omci-ng/omcid.json").decode("utf-8", "replace") or "null")
    except ValueError:
        return None
    if not isinstance(d, dict) or not isinstance(d.get("omcid"), dict):
        return None
    o = dict(d["omcid"])
    o["_pid"] = d.get("pid")
    return o


def driver_calls(lines):
    return [l for l in lines if " SEND " not in l and " EVENT " not in l and not NON_IOCTL.search(l)]


def reload_step(a, work, change, kv=None):
    """the step: the UCI edit (change: a.reload_kv, or kv when given) or none, the reload, its completion (omcid.json's
    last_reload is a new one and no re-registration is active), then quiet; res["reload_steps"] gets the record"""
    kvs = kv if kv is not None else (a.reload_kv if change else [])

    def fn(root, pr, res):
        rec = {"change": ["%s.%s.%s=%s" % x for x in kvs], "via": a.reload_via}
        res.setdefault("reload_steps", []).append(rec)
        if a.reload_via == "ubus":
            wait_for(lambda: (doc_of(root) or {}).get("interface", {}).get("ubus") is True, 15)
        d0 = doc_of(root) or {}
        rec["doc_before"] = d0
        if a.reload_via == "ubus" and d0.get("interface", {}).get("ubus") is not True:
            rec["error"] = "omcid's ubus object is not registered (omcid.json interface.ubus %r)" % d0.get("interface")
            return
        n0 = len(root.read("out/ioctl.log").decode("latin-1").splitlines())
        slog = os.path.join(work, res["tag"] + ".syslog")
        s0 = os.path.getsize(slog) if os.path.exists(slog) else 0
        for pkg, sec, opt, val in kvs:
            uci_set(root.p("etc/config/" + pkg), sec, opt, val)
        t0 = time.time()
        if a.reload_via == "sighup":
            os.kill(pr.pid, signal.SIGHUP)
        else:
            r = run_in(root.R, ["/bin/ubus", "-t", "150", "call", "omcid", "reload", json.dumps({"by": "exec_diff"})],
                       timeout=200, env={"PATH": "/bin:/sbin:/usr/bin", "QEMU_CPU": QCPU})
            rec["ubus_rc"] = r.returncode
            rec["ubus_out"] = r.stdout.decode("utf-8", "replace")
            rec["ubus_err"] = r.stderr.decode("utf-8", "replace")[-400:]
            try:
                rec["reply"] = json.loads(rec["ubus_out"]) if rec["ubus_out"].strip() else None
            except ValueError:
                rec["reply"] = None

        def done():
            d = doc_of(root) or {}
            lr, rr = d.get("last_reload"), d.get("reregistrations") or {}
            return lr is not None and lr != d0.get("last_reload") and not rr.get("active")
        rec["done"] = wait_for(done, a.start_timeout)
        last, t_last = -1, time.time()
        while time.time() - t_last < a.quiet and pr.poll() is None:
            n = len(root.read("out/ioctl.log"))
            if n != last:
                last, t_last = n, time.time()
            time.sleep(0.2)
        rec["took_s"] = round(time.time() - t0, 2)
        lines = root.read("out/ioctl.log").decode("latin-1").splitlines()
        rec["lines"] = driver_calls(lines[n0:])
        rec["doc"] = doc_of(root)
        rec["alive"] = pr.poll() is None
        try:
            with open(slog, "rb") as f:
                f.seek(s0)
                rec["syslog"] = f.read().decode("latin-1")
        except OSError:
            rec["syslog"] = ""
    return fn


ENV_LOCK_OPEN = 'open("/var/lock/fw_printenv.lock",'   # qemu's strace line of omng_env.c lock_take's open (one per env open)


def phase_env_opens(a, work, result):
    """TASKS #732 (W1147): THE ENV OPENS (the docstring) — one U-Boot env open per phase of OUR omcid, counted on qemu's strace of
    the config-change step's sessions"""
    print("=== THE ENV OPENS (TASKS #732): one U-Boot env open per phase (the start, a reload's plan, a re-registration's build)")
    got = {}
    for tag in ("rl_old", "rl_new", "rl"):
        try:
            txt = open(os.path.join(work, tag + ".stderr"), "rb").read().decode("latin-1")
            slog = open(os.path.join(work, tag + ".syslog"), "rb").read().decode("latin-1")
        except OSError as e:
            broken("env opens: %s's strace / syslog unreadable (%s)" % (tag, e))
        if "exit_group(" not in txt and " open(" not in txt:
            broken("env opens: %s.stderr holds no strace (QEMU_STRACE not in effect)" % tag)
        opens = txt.count(ENV_LOCK_OPEN)
        builds = slog.count("Reading MIB configuration from")
        if builds < 1:
            broken("env opens: %s built no MIB (no 'Reading MIB configuration' line)" % tag)
        # the phases: the start (its first MIB build inside it), each later build (a re-registration's), each reload's plan
        # (rl: the change and the no-change reload, reload_step x2)
        plans = 2 if tag == "rl" else 0
        want = 1 + (builds - 1) + plans
        got[tag] = {"opens": opens, "builds": builds, "plans": plans, "want": want}
        check("env opens: %s opened the U-Boot env %d time(s) = the start + %d later MIB build(s) + %d reload plan(s) (%d)" % (
              tag, opens, builds - 1, plans, want), opens == want)
    result["env_opens"] = got


def phase_reload(a, build, work, frames, abi, result):
    """TASKS #620: the config-change step (the docstring's THE CONFIG-CHANGE STEP)"""
    n = len(frames)
    print("=== THE CONFIG-CHANGE STEP (TASKS #620): %s via %s, OUR omcid configuring itself (no argv)" % (
          ", ".join(a.reload), a.reload_via))
    s2 = os.path.realpath(a.stock2)

    def prep(line, change, persist_out=False, persist_in=None):
        def fn(root):
            os.makedirs(root.p("var/run/omci-ng"), exist_ok=True)
            os.makedirs(root.p("fix/state"), exist_ok=True)
            open(root.p("fix/state/line"), "w").write(line + "\n")
            # the driver across a process (omcidev_core.h): rl_old leaves its driver state, rl_new starts on it — mod_onu
            # keeps its tables when omcid exits, so r653's NEW omcid met what the old one's teardown left
            if persist_out:
                open(root.p("fix/state/persist"), "w").write("1\n")
            if persist_in is not None:
                if not os.path.isfile(persist_in):
                    broken("rl_old left no driver state (%s): the restart's reference cannot start where it ended" % persist_in)
                shutil.copyfile(persist_in, root.p("fix/state/persist_in.bin"))
            uci_set(root.p("etc/config/gpon"), "onu", "mib_file", a.mib)   # --mib by name: no argv
            if a.reload_via == "ubus":
                src = os.path.join(s2, "bin/ubus")
                if not os.path.isfile(src):
                    broken("stock2 bin/ubus missing (the reload's client)")
                shutil.copyfile(src, root.p("bin/ubus"))
                os.chmod(root.p("bin/ubus"), 0o755)
                # its NEEDED libubus.so.20210603 (Root copies the library as libubus.so, the name stock2's omcid NEEDs)
                if not os.path.exists(root.p("lib/libubus.so.20210603")):
                    shutil.copyfile(root.p("lib/libubus.so"), root.p("lib/libubus.so.20210603"))
            for pkg, sec, opt, val in (a.reload_kv if change else []):
                uci_set(root.p("etc/config/" + pkg), sec, opt, val)
        return fn
    oroot, old = session(a, build, work, frames, "rl_old", ours=a.ours, prep=prep("0", False, persist_out=True),
                         argv_mode="none")
    result["sessions"].append(old)
    nroot, new = session(a, build, work, frames, "rl_new", ours=a.ours,
                         prep=prep("1", True, persist_in=oroot.p("out/state_persist.bin")), argv_mode="none")
    result["sessions"].append(new)
    frames2 = frames + [dict(f, label=(f.get("label") or "") + " (after the reload)") for f in frames]
    rroot, rl = session(a, build, work, frames2, "rl", ours=a.ours, prep=prep("0", False), argv_mode="none",
                        steps=[(n - 1, reload_step(a, work, True)), (2 * n - 1, reload_step(a, work, False))])
    result["sessions"].append(rl)
    for r_ in (old, new, rl):
        if not r_["loop"]:
            print("--- %s syslog (tail) ---\n%s" % (r_["tag"], tail(os.path.join(work, r_["tag"] + ".syslog"))))
            broken("OUR omcid (%s) never reached its receive loop (exit %s)" % (r_["tag"], r_["exit"]))
    steps = rl.get("reload_steps") or []
    if len(steps) < 1 or steps[0].get("error"):
        broken("the config-change step did not run: %s" % (steps[0].get("error") if steps else rl.get("stopped")))
    st, noop = steps[0], (steps[1] if len(steps) > 1 else None)
    check("reload: rl was fed both copies of the feed (%d of %d)%s" % (len(rl["frames"]), 2 * n, "; stopped: " +
          rl["stopped"] if rl["stopped"] else ""), len(rl["frames"]) == 2 * n)
    noreply = [f for f in rl["frames"] if not f["reply"] and frames2[f["k"]].get("expect_reply", True)]
    check("reload: every request of both copies got an answer (%d of %d)" % (len(rl["frames"]) - len(noreply),
          len(rl["frames"])), not noreply, ", ".join("k%d" % f["k"] for f in noreply[:8]))
    # --- the reload's evidence
    keys = [kv[2] for kv in a.reload_kv]
    d = st.get("doc") or {}
    rr = d.get("reregistrations") or {}
    last = rr.get("last") or {}
    print("   the step: %s; %.1f s; %d driver calls; doc reregistrations %s; last_reload %s" % (
          ", ".join(st["change"]), st.get("took_s", 0), len(st.get("lines", [])), json.dumps(rr),
          json.dumps(d.get("last_reload"))))
    if a.reload_via == "ubus":
        print("   ubus reply (rc %s): %s" % (st.get("ubus_rc"), (st.get("ubus_out") or st.get("ubus_err") or "").strip()[:400]))
        rp = st.get("reply") or {}
        check("reload: the ubus reply says result ok, reregistered, the changed keys as reasons, the line cycled, the MIB "
              "rebuilt", st.get("ubus_rc") == 0 and rp.get("result") == "ok" and rp.get("reregistered") is True and
              set(keys) <= set(rp.get("reasons") or []) and rp.get("line") == "cycled" and rp.get("mib") == "rebuilt",
              st.get("ubus_out"))
    check("reload: it completed (omcid.json: a new last_reload, no re-registration active)", st.get("done"))
    check("reload: omcid.json counts ONE re-registration, result ok, line cycled, the changed keys as its reasons",
          rr.get("count") == 1 and last.get("result") == "ok" and last.get("line") == "cycled" and
          set(keys) <= set(last.get("reasons") or []), json.dumps(rr))
    lines = [l for l in st.get("syslog", "").splitlines() if "[omcid]" in l]
    ok_line = [l for l in lines if "re-registered with the OLT in-process" in l]
    check("reload: ONE syslog line says the ONU re-registered in-process, naming the same pid (omcid kept running)",
          len(ok_line) == 1 and ("(pid %d)" % rl["pid"]) in ok_line[0] and st.get("alive"), lines[-4:])
    seq = [norm_line(l, abi) for l in st.get("lines", [])]
    sets = [k[0] for k in seq if k and "FIO_ONU_LINE_ENABLE_SET" in k[0]]
    check("reload: the line was switched off, then on, through omcid's own fd (LINE_ENABLE_SET 0 then 1)",
          len(sets) == 2 and sets[0].endswith("in=00000000") and sets[1].endswith("in=00000001"), sets)
    # THE ORDER (TASKS #620, bench r654 2026-10-17; the mechanism W795): no LAN-port call between the switch-off and the
    # switch-on — mod_onu refreshes a port's cached link status only with the line flag set, and an enable after a toggle
    # with the line off left the host link's receive path dead. The control: the rebuilt ME 11's enable IS in the stream,
    # after the switch-on (a window with no LAN call because there is none at all would prove nothing)
    keys = [k[0] if k else "" for k in seq]
    i_off = next((i for i, k in enumerate(keys) if "FIO_ONU_LINE_ENABLE_SET" in k and k.endswith("in=00000000")), None)
    i_on = next((i for i, k in enumerate(keys) if i_off is not None and i > i_off and "FIO_ONU_LINE_ENABLE_SET" in k and
                 k.endswith("in=00000001")), None)
    lan_re = re.compile(r"^onu FIO_LAN_PORT_(ENABLE|DISABLE|CFG_SET) ")
    in_win = [k for k in keys[i_off + 1:i_on] if lan_re.search(k)] if i_off is not None and i_on is not None else []
    lan_all = [(i, k) for i, k in enumerate(keys) if lan_re.search(k)]
    en_after = [k for i, k in lan_all if i_on is not None and i > i_on and "FIO_LAN_PORT_ENABLE " in k]
    print("   the order: switch-off at call %s, switch-on at %s; LAN-port calls at %s" % (
          i_off, i_on, ", ".join("%d %s" % (i, k.split()[1][13:]) for i, k in lan_all) or "none"))
    check("reload ORDER: no LAN-port call (FIO_LAN_PORT_ENABLE / _DISABLE / _CFG_SET) between LINE_ENABLE_SET 0 and 1 "
          "(%d in the window), the rebuilt ME 11's FIO_LAN_PORT_ENABLE after the switch-on (%d)" % (len(in_win), len(en_after)),
          i_off is not None and i_on is not None and not in_win and en_after, in_win[:4])
    if noop is not None and not noop.get("error"):
        nd = noop.get("doc") or {}
        check("reload (no change): no driver call, no re-registration (count still 1), last_reload.reregistered false%s" % (
              ", the ubus reply says not reregistered" if a.reload_via == "ubus" else ""),
              noop.get("done") and not noop.get("lines") and (nd.get("reregistrations") or {}).get("count") == 1 and
              (nd.get("last_reload") or {}).get("reregistered") is False and
              (a.reload_via != "ubus" or ((noop.get("reply") or {}).get("reregistered") is False)),
              "calls %d, doc %s, reply %s" % (len(noop.get("lines") or []), json.dumps(nd.get("reregistrations")),
                                              noop.get("ubus_out")))
    else:
        check("reload (no change): the second step ran", False, noop and noop.get("error"))
    # --- copy 1 of rl = rl_old (the same configuration, the same feed)
    fo = {f["k"]: f for f in old["frames"]}
    c1 = [f["k"] for f in rl["frames"] if f["k"] < n and not reply_equal(f["reply"], (fo.get(f["k"]) or {}).get("reply"))]
    check("reload: before the change rl answers as rl_old (%d of %d replies differ)" % (len(c1), n), not c1, c1[:8])
    # --- copy 2 of rl vs rl_new (r653's restart with the new configuration)
    post = {"tag": "rl(after)", "frames": [dict(f, k=f["k"] - n) for f in rl["frames"] if f["k"] >= n],
            "teardown": rl["teardown"], "state_pop": rl["state_pop"], "state_close": rl["state_close"],
            "killed": rl["killed"]}
    ref_lines = list(old["teardown"]) + startup_of(nroot)[0]
    xd = xdiff(new, StreamRoot(ref_lines), post, StreamRoot(st.get("lines", [])), frames, abi, "restart", "reload",
               verbose=True)
    result["xdiff_reload"] = xd
    sd = xd["startup"]
    hits = {e["id"]: 0 for e in RELOAD_LEDGER}
    unexpl = []
    for side, lst in (("restart", sd["only_a"]), ("reload", sd["only_b"])):
        for key, c in lst:
            e = next((e for e in RELOAD_LEDGER if e["side"] == side and re.search(e["key"], key)), None)
            if e:
                hits[e["id"]] += c
            else:
                unexpl.append("%s %dx %s" % (side, c, key))
    print("--- the RELOAD LEDGER (the in-process re-registration vs r653's process restart):")
    for e in RELOAD_LEDGER:
        print("   %-14s %-7s %4d call(s): %s" % (e["id"], e["side"], hits[e["id"]], e["cause"][:150]))
    for u in unexpl:
        print("   UNEXPLAINED %s" % u[:200])
    check("reload vs restart: the re-registration's driver calls = the old process's teardown + the new one's start-up, "
          "up to the ledger (%d vs %d calls; %d one-sided call(s) unexplained; order %s)" % (sd["n_a"], sd["n_b"],
          len(unexpl), "same" if not sd["order_differs"] else "differs for " + ", ".join(sd["order_differs"][:4])),
          not unexpl and not sd["order_differs"], unexpl[:6])
    absent = [i for i, c in hits.items() if not c]
    check("reload vs restart: every ledger entry occurs (%s)" % ", ".join("%s %d" % kv for kv in hits.items()), not absent)
    check("reload vs restart: after the re-registration every reply equals the restarted process's (%d of %d differ)"
          % (xd["reply_diffs"], n), xd["reply_diffs"] == 0)
    check("reload vs restart: after the re-registration every frame triggers the same driver calls (%d frames differ)"
          % xd["ioctl_diffs"], xd["ioctl_diffs"] == 0)
    check("reload vs restart: the SIGTERM teardown issues the same calls (%d vs %d)" % (xd["teardown"]["n_a"],
          xd["teardown"]["n_b"]), xd["teardown"]["equal"] and not xd["teardown"]["killed"])
    for key, what in (("state_pop", "at the last pop"), ("state_close", "after the shutdown")):
        sx = xd[key]
        check("reload vs restart: the driver state %s is the same (%d vs %d lines)" % (what, sx["n_a"], sx["n_b"]),
              sx["present"] and sx["equal"], "" if sx["present"] else "a dump is missing")
    # --- the control (can FAIL): the change reached the OLT's view
    cd = [f["k"] - n for f in rl["frames"] if f["k"] >= n and not reply_equal(f["reply"], (fo.get(f["k"] - n) or {}).get("reply"))]
    check("control (can FAIL): after the re-registration rl's replies are NOT rl_old's (%d of %d differ: the change is "
          "visible to the OLT)" % (len(cd), n), len(cd) > 0, "a change no reply shows (pick a reply-visible key)")



# ------------------------------------------------------------------ TASKS #666: the MIB build fallback
FB_BAD = "fallback_bad.ini"
FB_PROFILE = "x_fbprof"   # W1334 part M34: the owner's profile whose template (mib_text) is the bad one
# (W1203: the switch mod_omcid is retired — W1189 §2 G4 — and no longer listed)
FB_ONU = ("iopmask", "igmp_version", "mib_customized", "vendor_id", "ont_version", "equipment_id", "omcc_version", "mib_file",
          "uni_type", "veip_layout", "pon_slot", "ip_hosts", "tm_option", "cp_hw_ver_sync", "ident_pad")


def fb_bad_template(text):
    """the template with its ONU-G line's attribute 5 set to 1 (limit 0..0: the validate refuses it, -7); (text, line number)"""
    lines = text.split("\n")
    for i, l in enumerate(lines):
        t = l.split()
        if len(t) >= 7 and t[0] == "256" and t[1] == "0":
            t[6] = "1"
            lines[i] = " ".join(t)
            return "\n".join(lines), i + 1
    broken("the --mib template has no ONU-G (256 0) line with five attributes: no bad line can be made")


def phase_fallback(a, build, work, frames, abi, result):
    """TASKS #666: THE MIB BUILD FALLBACK (the docstring)"""
    n = len(frames)
    print("=== THE MIB BUILD FALLBACK (TASKS #666): OUR omcid with a template whose ONU-G line is refused, at the start and "
          "at a reload")
    s2 = os.path.realpath(a.stock2)
    good = a.mib
    bad_line = [0]

    def prep(mib_file, defaults=False):
        def fn(root):
            os.makedirs(root.p("var/run/omci-ng"), exist_ok=True)
            os.makedirs(root.p("fix/state"), exist_ok=True)
            open(root.p("fix/state/line"), "w").write("0\n")
            # the shipped defaults' auto template (data_1g_8q_us1280_ds512.ini) must exist beside --mib
            if not os.path.isfile(root.p("etc/mibs/" + DEFAULT_MIB)):
                shutil.copyfile(os.path.join(s2, "etc/mibs", DEFAULT_MIB), root.p("etc/mibs/" + DEFAULT_MIB))
            txt, bad_line[0] = fb_bad_template(open(root.p("etc/mibs/" + good)).read())
            open(root.p("etc/mibs/" + FB_BAD), "w").write(txt)
            if defaults:
                for o in FB_ONU:
                    uci_set(root.p("etc/config/gpon"), "onu", o, "")
            else:
                uci_set(root.p("etc/config/gpon"), "onu", "mib_file", mib_file)
            src = os.path.join(s2, "bin/ubus")
            if not os.path.isfile(src):
                broken("stock2 bin/ubus missing (the reload's client)")
            shutil.copyfile(src, root.p("bin/ubus"))
            os.chmod(root.p("bin/ubus"), 0o755)
            if not os.path.exists(root.p("lib/libubus.so.20210603")):
                shutil.copyfile(root.p("lib/libubus.so"), root.p("lib/libubus.so.20210603"))
        return fn
    if a.reload_via != "ubus":
        broken("--fallback reads the reload's ubus reply: --reload-via ubus")
    a.reload_kv = []
    frames2 = frames + [dict(f, label=(f.get("label") or "") + " (after the reload)") for f in frames]
    rroot, ref = session(a, build, work, frames, "fb_ref", ours=a.ours, prep=prep("", defaults=True), argv_mode="none")
    result["sessions"].append(ref)
    sroot, st = session(a, build, work, frames2, "fb_start", ours=a.ours, prep=prep(FB_BAD), argv_mode="none",
                        steps=[(n - 1, reload_step(a, work, True, kv=[])),
                               (2 * n - 1, reload_step(a, work, True, kv=[("gpon", "onu", "mib_file", good)]))])
    result["sessions"].append(st)
    if not ref["loop"]:
        print("--- fb_ref syslog (tail) ---\n%s" % tail(os.path.join(work, "fb_ref.syslog")))
        broken("OUR omcid (fb_ref, the shipped defaults) never reached its receive loop (exit %s)" % ref["exit"])
    # --- W1334 part M34: A PROFILE THE LOADER CANNOT JUDGE (a value only the class's validator refuses, at the build): the owner's
    # profile — a local profile document in /etc/omci-ng/models, its template inline (mib_text = the bad template), named by
    # gpon.onu.persona — falls back at the start as a named template does: the last defence beside the loader's own refusals.
    # (Before the start's session below, which returns early when its daemon never reaches the loop)

    def prep_profile(root):
        prep("", defaults=True)(root)
        txt, _ = fb_bad_template(open(root.p("etc/mibs/" + good)).read())
        os.makedirs(root.p("etc/omci-ng/models"), exist_ok=True)
        doc = {"format": 4, "device": {"name": FB_PROFILE, "label": "Fallback test", "model": FB_PROFILE, "evidence": "provisional"},
               "model": {"id": FB_PROFILE, "mib_text": txt}}
        open(root.p("etc/omci-ng/models/%s.json" % FB_PROFILE), "w").write(json.dumps(doc))
        uci_set(root.p("etc/config/gpon"), "onu", "persona", FB_PROFILE)
    proot, pf = session(a, build, work, frames, "fb_profile", ours=a.ours, prep=prep_profile, argv_mode="none")
    result["sessions"].append(pf)
    pdoc = doc_of(proot) or {}
    fb = pdoc.get("mib_fallback") or {}
    plog = open(os.path.join(work, "fb_profile.syslog"), "rb").read().decode("latin-1")
    pplain = [l for l in plog.splitlines() if "The MIB cannot be built from the settings" in l]
    check("fallback profile: the daemon reached its receive loop on an owner's profile whose MIB cannot be built (exit %s)" %
          pf["exit"], pf["loop"], "init failed" if pf.get("init_failed") else "")
    check("fallback profile: omcid.json mib_fallback = start, defaults, persona:%s, rc -7; the defaults' template runs, ONE plain "
          "line names it" % FB_PROFILE,
          fb.get("when") == "start" and fb.get("running") == "defaults" and fb.get("template") == "persona:" + FB_PROFILE and
          fb.get("rc") == -7 and (pdoc.get("mib") or {}).get("template") == DEFAULT_MIB and len(pplain) == 1 and
          ("MIB file persona:%s" % FB_PROFILE) in pplain[0], json.dumps(fb) + " " + json.dumps(pplain[:2]))
    fr2 = {f["k"]: f for f in ref["frames"]}
    d4 = [f["k"] for f in pf["frames"] if not reply_equal(f["reply"], (fr2.get(f["k"]) or {}).get("reply"))]
    check("fallback profile: every request answered as the shipped defaults answer it (%d of %d differ)" % (len(d4), n),
          len(pf["frames"]) >= n and not d4, d4[:8])
    # --- the start
    doc_s = (st.get("reload_steps") or [{}])[0].get("doc_before") or {}
    fb = doc_s.get("mib_fallback") or {}
    slog = open(os.path.join(work, "fb_start.syslog"), "rb").read().decode("latin-1")
    plain = [l for l in slog.splitlines() if "The MIB cannot be built from the settings" in l]
    check("fallback start: the daemon reached its receive loop on a configuration whose MIB cannot be built (exit %s)" %
          st["exit"], st["loop"], "init failed" if st.get("init_failed") else "")
    if not st["loop"]:
        print("--- fb_start syslog (tail) ---\n%s" % tail(os.path.join(work, "fb_start.syslog")))
        return
    # (W1334 part M12: the loader's line names the attribute ONU-G's validator refused — the template's attribute 5)
    check("fallback start: omcid.json mib_fallback = start, defaults, %s line %d, rc -7, omcc 160" % (FB_BAD, bad_line[0]),
          fb.get("when") == "start" and fb.get("running") == "defaults" and fb.get("template") == FB_BAD and
          fb.get("line") == bad_line[0] and fb.get("rc") == -7 and fb.get("omcc") == 160 and
          fb.get("error") == "Managed Entity 256@0 creation error -7: its class refuses attribute(s) 5" and
          (doc_s.get("mib") or {}).get("template") == DEFAULT_MIB, json.dumps(fb))
    check("fallback start: ONE plain syslog line names the setting (OMCC version, the file, the line)",
          len(plain) == 1 and ("MIB file %s, line %d: Managed Entity 256@0 creation error -7" % (FB_BAD, bad_line[0]))
          in plain[0] and "OMCC version 160" in plain[0] and plain[0].rstrip().endswith("apply it again."), plain[:2])
    sl = [norm_line(l, abi) for l in startup_of(sroot)[0]]
    keys = [k[0] if k else "" for k in sl]
    lan_en = [i for i, k in enumerate(keys) if re.search(r"^onu FIO_LAN_PORT_ENABLE len=4 in=00000000$", k)]
    line_on = [i for i, k in enumerate(keys) if "FIO_ONU_LINE_ENABLE_SET" in k and k.endswith("in=00000001")]
    check("fallback start: the start-up enables the host link's LAN port (%d) and then the PON line (omci_api_start ran: %d)" %
          (len(lan_en), len(line_on)), lan_en and line_on and max(lan_en) < max(line_on), keys[-6:])
    fr = {f["k"]: f for f in ref["frames"]}
    d1 = [f["k"] for f in st["frames"] if f["k"] < n and not reply_equal(f["reply"], (fr.get(f["k"]) or {}).get("reply"))]
    check("fallback start: every request answered as the shipped defaults answer it (%d of %d differ)" % (len(d1), n),
          len(st["frames"]) >= n and not d1, d1[:8])
    steps = st.get("reload_steps") or []
    if len(steps) < 2 or any(x.get("error") for x in steps):
        broken("the fallback session's reload steps did not run: %s" % [x.get("error") for x in steps])
    same, fix = steps
    rp = same.get("reply") or {}
    dd = same.get("doc") or {}
    check("fallback start, the same settings reloaded: refused, no re-registration, no driver call, the reason in last_reload",
          same.get("done") and rp.get("result") == "refused" and rp.get("reregistered") is False and not same.get("lines") and
          (dd.get("reregistrations") or {}).get("count") == 0 and
          any(x.get("key") == "configuration" for x in (dd.get("last_reload") or {}).get("refused") or []),
          "reply %s, %d calls" % (same.get("ubus_out", "")[:300], len(same.get("lines") or [])))
    rp = fix.get("reply") or {}
    dd = fix.get("doc") or {}
    check("fallback start, the good template reloaded: ok, re-registered, mib_fallback cleared, the template it names runs",
          fix.get("done") and rp.get("result") == "ok" and rp.get("reregistered") is True and
          dd.get("mib_fallback") is None and (dd.get("mib") or {}).get("template") == good and fix.get("alive"),
          "reply %s; mib_fallback %s" % (fix.get("ubus_out", "")[:300], json.dumps(dd.get("mib_fallback"))))
    d2 = [f["k"] - n for f in st["frames"] if f["k"] >= n and
          not reply_equal(f["reply"], (fr.get(f["k"] - n) or {}).get("reply"))]
    check("fallback start: after the refused reload the requests are still answered as the defaults answer them (%d differ)"
          % len(d2), len([f for f in st["frames"] if f["k"] >= n]) == n and not d2, d2[:8])
    # --- the reload
    lroot, rl = session(a, build, work, frames2, "fb_reload", ours=a.ours, prep=prep(good), argv_mode="none",
                        steps=[(n - 1, reload_step(a, work, True, kv=[("gpon", "onu", "mib_file", FB_BAD)]))])
    result["sessions"].append(rl)
    if not rl["loop"]:
        broken("OUR omcid (fb_reload, the good template) never reached its receive loop (exit %s)" % rl["exit"])
    stp = (rl.get("reload_steps") or [{}])[0]
    if stp.get("error") or not stp:
        broken("the reload step did not run: %s" % stp.get("error"))
    rp = stp.get("reply") or {}
    dd = stp.get("doc") or {}
    fb = dd.get("mib_fallback") or {}
    print("   the bad reload: %.1f s; %d driver calls; reply %s" % (stp.get("took_s", 0), len(stp.get("lines") or []),
                                                                   (stp.get("ubus_out") or "").strip()[:300]))
    check("fallback reload: refused, re-registered, the MIB rebuilt, the reason named, omcid kept running",
          stp.get("done") and rp.get("result") == "refused" and rp.get("reregistered") is True and rp.get("mib") == "rebuilt"
          and "configuration" in [x.get("key") for x in (rp.get("refused") or []) if isinstance(x, dict)]
          and stp.get("alive"), stp.get("ubus_out"))
    check("fallback reload: omcid.json mib_fallback = reload, previous, %s line %d, rc -7; the template running is %s" %
          (FB_BAD, bad_line[0], good), fb.get("when") == "reload" and fb.get("running") == "previous" and
          fb.get("template") == FB_BAD and fb.get("line") == bad_line[0] and fb.get("rc") == -7 and
          (dd.get("mib") or {}).get("template") == good, json.dumps(fb))
    slog = (stp.get("syslog") or "").splitlines()
    nl = [l for l in slog if "The new settings were not applied" in l]
    check("fallback reload: ONE plain syslog line says the settings were refused and the previous ones rebuilt",
          len(nl) == 1 and "previous settings were rebuilt" in nl[0] and nl[0].rstrip().endswith("(pid %d)." % rl["pid"]),
          nl[:2])
    seq = [norm_line(l, abi) for l in stp.get("lines", [])]
    keys = [k[0] if k else "" for k in seq]
    lan_re = re.compile(r"^onu FIO_LAN_PORT_(ENABLE|DISABLE|CFG_SET) ")
    i_off = next((i for i, k in enumerate(keys) if "FIO_ONU_LINE_ENABLE_SET" in k and k.endswith("in=00000000")), None)
    i_on = next((i for i, k in enumerate(keys) if i_off is not None and i > i_off and "FIO_ONU_LINE_ENABLE_SET" in k and
                 k.endswith("in=00000001")), None)
    lan = [(i, k) for i, k in enumerate(keys) if lan_re.search(k)]
    in_win = [k for i, k in lan if i_off is not None and i_on is not None and i_off < i < i_on]
    last = lan[-1][1] if lan else ""
    check("fallback reload: the host link's port ends ENABLED after the line came back on, no LAN-port call in the line-off "
          "window (%s)" % (last.split()[1] if last else "no LAN-port call"),
          i_on is not None and lan and lan[-1][0] > i_on and "FIO_LAN_PORT_ENABLE " in last and not in_win, in_win[:4])
    f1 = {f["k"]: f for f in rl["frames"] if f["k"] < n}
    d3 = [f["k"] - n for f in rl["frames"] if f["k"] >= n and
          not reply_equal(f["reply"], (f1.get(f["k"] - n) or {}).get("reply"))]
    check("fallback reload: after it the requests are answered as before it (the previous MIB, %d of %d differ)" % (len(d3), n),
          len([f for f in rl["frames"] if f["k"] >= n]) == n and not d3, d3[:8])



def phase_record(a, build, work, frames, abi, result):
    """W1011: THE RECORDING SETTING (the docstring) — gpon.onu.omci_record obeyed at the start and at a reload"""
    n = len(frames)
    print("=== THE RECORDING SETTING (W1011): gpon.onu.omci_record off at the start, and switched off by a reload")
    s2 = os.path.realpath(a.stock2)
    if a.reload_via != "ubus":
        broken("--record-setting reads the reload's ubus reply: --reload-via ubus")

    def prep(value):
        def fn(root):
            os.makedirs(root.p("var/run/omci-ng"), exist_ok=True)
            os.makedirs(root.p("fix/state"), exist_ok=True)
            open(root.p("fix/state/line"), "w").write("0\n")
            uci_set(root.p("etc/config/gpon"), "onu", "mib_file", a.mib)   # --mib by name: no argv
            if value is not None:
                uci_set(root.p("etc/config/gpon"), "onu", "omci_record", value)
            src = os.path.join(s2, "bin/ubus")
            if not os.path.isfile(src):
                broken("stock2 bin/ubus missing (the reload's client)")
            shutil.copyfile(src, root.p("bin/ubus"))
            os.chmod(root.p("bin/ubus"), 0o755)
            if not os.path.exists(root.p("lib/libubus.so.20210603")):
                shutil.copyfile(root.p("lib/libubus.so"), root.p("lib/libubus.so.20210603"))
        return fn

    def rec_state(root):
        """(enabled, records) of the recording the side's omcid keeps, or (None, None): no recording"""
        rg = _omci_log().read_recording(root.p("var/run/omci-ng/omci.log"))
        return (None, None) if rg is None else (rg[0].get("enabled"), len(rg[1]))

    before = {}
    reload_fn = reload_step(a, work, True, kv=[("gpon", "onu", "omci_record", "0")])

    def count_then_reload(root, pr, res):
        before["state"] = rec_state(root)
        reload_fn(root, pr, res)
    off_root, off = session(a, build, work, frames, "rec_off", ours=a.ours, prep=prep("0"), argv_mode="none")
    result["sessions"].append(off)
    frames2 = frames + [dict(f, label=(f.get("label") or "") + " (after the reload)") for f in frames]
    rl_root, rl = session(a, build, work, frames2, "rec_rl", ours=a.ours, prep=prep(None), argv_mode="none",
                          steps=[(n - 1, count_then_reload)])
    result["sessions"].append(rl)
    for r_ in (off, rl):
        if not r_["loop"]:
            print("--- %s syslog (tail) ---\n%s" % (r_["tag"], tail(os.path.join(work, r_["tag"] + ".syslog"))))
            broken("OUR omcid (%s) never reached its receive loop (exit %s)" % (r_["tag"], r_["exit"]))
    stp = (rl.get("reload_steps") or [{}])[0]
    if stp.get("error") or not stp.get("done") or "state" not in before:
        broken("the reload of rec_rl did not complete: %s" % (stp.get("error") or "no new last_reload in omcid.json"))
    said = lambda tag, what: len(re.findall(r"\[omcid\] OMCI recording %s \(gpon\.onu\.omci_record\)" % what,
                                            open(os.path.join(work, tag + ".syslog"), errors="replace").read()))
    e_off, n_off = rec_state(off_root)
    result["record_setting"] = {"off": [e_off, n_off], "before_reload": list(before["state"]), "after": list(rec_state(rl_root))}
    check("record off at the start: every frame fed (%d of %d)" % (len(off["frames"]), n), len(off["frames"]) == n)
    check("record off at the start: the recording says off and holds no record (enabled %s, %s records)" % (e_off, n_off),
          e_off == 0 and n_off == 0)
    check("record off at the start: ONE syslog line says the recording is off (%d)" % said("rec_off", "off"),
          said("rec_off", "off") == 1)
    e_b, n_b = before["state"]
    check("record on (option absent): the first feed is recorded, a record per request and per answer at least (enabled %s, "
          "%s records for %d frames)" % (e_b, n_b, n), e_b == 1 and n_b is not None and n_b >= 2 * n)
    e_a, n_a = rec_state(rl_root)
    check("record switched off by the reload: the recording says off and holds no record of the second feed (enabled %s, %s "
          "records, %s before the reload; %d of %d frames fed)" % (e_a, n_a, n_b, len(rl["frames"]), 2 * n),
          e_a == 0 and n_a == n_b and len(rl["frames"]) == 2 * n)
    check("record switched off by the reload: ONE syslog line says so (%d)" % said("rec_rl", "off"), said("rec_rl", "off") == 1)


LT_FILE = "tmp/log/omcid_debug"                  # OMCID_CFG_LOG_FILE, the default target, in the session root
LT_LINE = re.compile(r"\[omcid\] The log cannot be written to /dev/console \(([^)]*)\): it goes to /tmp/log/omcid_debug instead\.")


def phase_log_target(a, build, work, frames, abi, result):
    """OMCID-FIX(log target fallback): THE LOG TARGET (the docstring) — an unopenable -l target at the start and at a reload"""
    n = len(frames)
    print("=== THE LOG TARGET: an unopenable log target (the serial console without one) at the start and at a reload")
    s2 = os.path.realpath(a.stock2)
    if a.reload_via != "ubus":
        broken("--log-target reads the reload's ubus reply: --reload-via ubus")

    def prep(console):
        def fn(root):
            os.makedirs(root.p("var/run/omci-ng"), exist_ok=True)
            os.makedirs(root.p("fix/state"), exist_ok=True)
            open(root.p("fix/state/line"), "w").write("0\n")
            uci_set(root.p("etc/config/gpon"), "onu", "mib_file", a.mib)   # --mib by name: no argv
            uci_set(root.p("etc/config/gpon"), "onu", "omci_log_to_console", console)
            if os.path.lexists(root.p("dev/console")):
                broken("the session root already has a dev/console")
            os.makedirs(root.p("dev/console"))           # unopenable for writing: EISDIR
            src = os.path.join(s2, "bin/ubus")
            if not os.path.isfile(src):
                broken("stock2 bin/ubus missing (the reload's client)")
            shutil.copyfile(src, root.p("bin/ubus"))
            os.chmod(root.p("bin/ubus"), 0o755)
            if not os.path.exists(root.p("lib/libubus.so.20210603")):
                shutil.copyfile(root.p("lib/libubus.so"), root.p("lib/libubus.so.20210603"))
        return fn

    def logtext(root, rel):
        try:
            return root.read(rel).decode("utf-8", "replace")
        except OSError:
            return ""

    def target(d):
        lg = (d or {}).get("log") or {}
        return lg.get("target"), lg.get("target_source")

    seen = {}
    to_file = reload_step(a, work, True, kv=[("gpon", "onu", "omci_log_to_console", "0")])
    to_console = reload_step(a, work, True, kv=[("gpon", "onu", "omci_log_to_console", "1")])

    def start_steps(root, pr, res):
        seen["start_file"] = logtext(root, LT_FILE)
        seen["start_doc"] = doc_of(root)
        to_file(root, pr, res)
        seen["file_after"] = logtext(root, LT_FILE)
        os.rmdir(root.p("dev/console"))
        open(root.p("dev/console"), "w").close()        # openable now: a regular file stands for the console
        to_console(root, pr, res)

    def rl_steps(root, pr, res):
        seen["rl_file_before"] = logtext(root, LT_FILE)
        to_console(root, pr, res)
        seen["rl_file_after"] = logtext(root, LT_FILE)

    frames2 = frames + [dict(f, label=(f.get("label") or "") + " (after the reloads)") for f in frames]
    st_root, st = session(a, build, work, frames2, "lt_start", ours=a.ours, prep=prep("1"), argv_mode="none",
                          steps=[(n - 1, start_steps)])
    result["sessions"].append(st)
    rl_root, rl = session(a, build, work, frames2, "lt_rl", ours=a.ours, prep=prep("0"), argv_mode="none",
                          steps=[(n - 1, rl_steps)])
    result["sessions"].append(rl)
    slog = lambda tag: open(os.path.join(work, tag + ".syslog"), errors="replace").read()

    # --- the start on an unopenable target
    check("log target at the start: the daemon reaches its receive loop with an unopenable log target (exit %s)" % st["exit"],
          st["loop"], tail(os.path.join(work, "lt_start.stderr"), 400))
    if not st["loop"]:
        return
    lines = LT_LINE.findall(slog("lt_start"))
    check("log target at the start: ONE plain syslog line names the target, its error and the file written instead (%d: %s)" %
          (len(lines), lines[:1]), len(lines) == 1 and lines[0] == "Is a directory")
    check("log target at the start: the file written instead holds that line",
          LT_LINE.search(seen.get("start_file", "")) is not None, seen.get("start_file", "")[-300:])
    check("log target at the start: omcid.json log.target is the file written, target_source default (%s)" %
          (target(seen.get("start_doc")),), target(seen.get("start_doc")) == ("/tmp/log/omcid_debug", "default"))
    steps = st.get("reload_steps") or []
    if len(steps) != 2 or any(x.get("error") or not x.get("done") for x in steps):
        broken("lt_start's reloads did not complete: %s" % [x.get("error") or ("done" if x.get("done") else "not done")
                                                            for x in steps])
    # --- the reload onto the file it already writes
    check("log target reload onto the file: the file is kept, not emptied (the start's line still in it)",
          LT_LINE.search(seen.get("file_after", "")) is not None, seen.get("file_after", "")[-300:])
    check("log target reload onto the file: omcid.json log.target is the file, target_source uci (%s)" %
          (target(steps[0].get("doc")),), target(steps[0].get("doc")) == ("/tmp/log/omcid_debug", "uci"))
    # --- the reload onto an openable console switches to it
    check("log target reload onto an openable target: omcid.json log.target /dev/console, target_source uci (%s)" %
          (target(steps[1].get("doc")),), target(steps[1].get("doc")) == ("/dev/console", "uci"))
    con = logtext(st_root, "dev/console")
    check("log target reload onto an openable target: the log goes there (the reload's own line is in it)",
          "Applied at once" in con, con[-300:])
    check("log target at the start: every frame of both feeds answered (%d of %d)" % (len(st["frames"]), 2 * n),
          len(st["frames"]) == 2 * n)
    # --- a reload onto an unopenable target
    check("log target at a reload: the daemon runs on (exit %s)" % rl["exit"], rl["loop"] and
          ((rl.get("reload_steps") or [{}])[0].get("alive") is True))
    if not rl["loop"]:
        return
    stp = (rl.get("reload_steps") or [{}])[0]
    if stp.get("error") or not stp.get("done"):
        broken("lt_rl's reload did not complete: %s" % (stp.get("error") or "no new last_reload in omcid.json"))
    lines = LT_LINE.findall(stp.get("syslog") or "")
    check("log target at a reload: ONE plain syslog line names the target, its error and the file written instead (%d)" %
          len(lines), len(lines) == 1 and lines[0] == "Is a directory")
    before, after = seen.get("rl_file_before", ""), seen.get("rl_file_after", "")
    check("log target at a reload: the file keeps its earlier lines and gets the line",
          bool(before) and after.startswith(before) and LT_LINE.search(after[len(before):]) is not None,
          (len(before), after[-300:]))
    check("log target at a reload: omcid.json log.target is the file written, target_source default (%s)" %
          (target(stp.get("doc")),), target(stp.get("doc")) == ("/tmp/log/omcid_debug", "default"))
    check("log target at a reload: every frame of both feeds answered (%d of %d)" % (len(rl["frames"]), 2 * n),
          len(rl["frames"]) == 2 * n)
    result["log_target"] = {"start": target(seen.get("start_doc")), "reloads": [target(x.get("doc")) for x in steps],
                            "rl": target(stp.get("doc"))}


if __name__ == "__main__":
    sys.exit(main())
