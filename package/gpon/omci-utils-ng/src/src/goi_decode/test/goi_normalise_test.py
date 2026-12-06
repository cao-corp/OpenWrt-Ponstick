#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""goi_normalise_test.py — `omng goi_normalise` (TASKS #544, port_scoping/a4_specs/W645_goi_p0p1_normalise.md).

    goi_normalise_test.py --host <build/host/gd_host> --omng <build/mips/omng> --optic <vendor optic CLI>
                          --stock2 <unpacked/stock2> --defaults <our goi_defaults> --cc <mips gcc> --work <dir>
                          [--mutants]

Every calibration here is SYNTHETIC (invented numbers); a unit's own values never enter a committed file (D12).
Check groups (each check is named):
  plan.*    gd_norm (the PURE plan, host build with ASan/UBSan) on vectors: misplaced → the keys added, overlay = goi_defaults
            byte for byte + one block; correct layout / both present / not calibrated → nothing; partial (one key, one power
            level, a pair completed from goi_config or goi_defaults); every quoting form copied verbatim; goi_defaults without a
            final newline; refusals (unparsed line, NUL, a line fgets(512) would split, a non-decimal / negative / hex /
            > int16 value, P0 >= P1, an incomplete pair, no goi_defaults) — and the overlay re-read by an INDEPENDENT Python
            model of the CLI's parser (W630 §3.1): the merged view differs from the plain one in exactly the added keys
  doc.*     goi_decode's document with --normaliser (optic.sh carries the call): the added keys read "from calibration" with
            the unit's value, their transmitter.* source leaves `ignored`; the normaliser block; without it: stock's view
  mips.*    the applet under qemu (tools/image_box.py run_root: a box holding stock2's uClibc libs and the VENDOR optic CLI):
            --plan/--overlay = the host plan; a refusal is rc 1; no goi_config = rc 0; the stdout lines never carry a value;
            --bind / --unbind (gone with W908, #658 F-B: the boot applies the overlay in process) are refused as unknown
            options; `qemu -strace`: no file opened for writing, no mount, no fw_env / mtd / goi_config
  e2e.*     the VENDOR `optic config_apply` itself, its ioctls captured by a test-only shim (ioctl_dump_shim.c, loaded as
            libm.so.0 in the box): with the overlay as goi_defaults (what the boot hands config_apply in process since W908;
            a bind mount until then), bosa_tx_cfg_set (0x8022cf02) carries the calibration's P0_n/P1_n at +0x12+2n /
            +0x18+2n and EVERY other ioctl byte is identical to the run without it; the correct layout = identical streams
  mutant.*  (--mutants) gd_core.c mutated four ways and rebuilt for the host — each mutant must FAIL the plan/doc groups
rc 0 all passed · 1 a check failed · 2 BROKEN PROBE (a tool or an input missing: nothing was measured)
LIMITS: emulation — no driver: the e2e group proves what the CLI HANDS the driver, not what the driver does with it (that is
W644 §2). (The box runs in a private user+mount namespace; since W908 nothing mounts, so
not exercised. Syslog is not captured (no /dev/log in the box).
"""
import argparse, json, os, re, shutil, stat, subprocess, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import image_box  # noqa: E402  (W929: THE image box)
import mutlib  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))          # omci-utils-ng
sys.dont_write_bytecode = True
FAILS = []


class Broken(Exception):
    pass


def check(name, cond, detail=""):
    if not cond:
        FAILS.append(name)
        print("FAIL %s %s" % (name, str(detail)[:600]))
    else:
        print("ok   %s" % name)
    return cond


# ------------------------------------------------------------------------------- an independent model of the CLI
# (W630 §3.1: fgets(512), " # %1s" comment skip, five `config goi` patterns, five `option` patterns, exact section.key)
CFG_RX = [re.compile(r'config "goi" "([^"]{1,63})'), re.compile(r"config 'goi' '([^']{1,63})"),
          re.compile(r'config goi\s*"([^"]{1,63})'), re.compile(r"config goi\s*'([^']{1,63})"), re.compile(r"config goi\s*(\S{1,63})")]
OPT_RX = [re.compile(r'\s*option\s*"([^"]{1,63})"\s*"([^"]{1,63})'), re.compile(r'\s*option\s*(\S{1,63})\s*"([^"]{1,63})'),
          re.compile(r"\s*option\s*'([^']{1,63})'\s*'([^']{1,63})"), re.compile(r"\s*option\s*(\S{1,63})\s*'([^']{1,63})"),
          re.compile(r"\s*option\s*(\S{1,63})\s*(\S{1,63})")]


def cli_load(text, table):
    sect = ""
    for line in text.splitlines(True):
        if re.match(r"\s*#\s*\S", line) or line == "\n":
            continue
        m = None
        for rx in CFG_RX:
            m = rx.match(line)
            if m:
                sect = m.group(1)
                break
        if m:
            continue
        for rx in OPT_RX:
            m = rx.match(line)
            if m:
                table["%s.%s" % (sect, m.group(1))] = m.group(2)
                break
    return table


def merged(defaults, cfg):
    return cli_load(cfg, cli_load(defaults, {}))


# ------------------------------------------------------------------------------------------------ the vectors
CAL = ("\nconfig goi 'global'\n\toption CalibrationTimestamp '2001-02-03T04:05; OCAL V7.5.1'\n"
       "\nconfig goi 'monitor'\n\toption Dref0_PL0 '123'\n\toption Dref1_PL0 '987'\n"
       "\nconfig goi 'measurement'\n\toption V0K_Tref '1255'\n")


def cfg(transmitter=(), transmit_power=(), extra=""):
    s = CAL + "\nconfig goi 'transmitter'\n\toption TxEnableDelay '8'\n"
    for o in transmitter:
        s += o + "\n"
    s += "\nconfig goi 'transmit_power'\n"
    for o in transmit_power:
        s += o + "\n"
    return s + extra


V = {   # name: (goi_config, goi_defaults override or None, expected verdict, expected added {key: text}, refusal code)
    "misplaced": (cfg(["\toption P0_0 '111'", "\toption P1_0 '2222'"]), None, "added",
                  {"transmit_power.P0_0": "111", "transmit_power.P1_0": "2222"}, ""),
    "correct": (cfg([], ["\toption P0_0 '111'", "\toption P1_0 '2222'"]), None, "nothing", {}, ""),
    "both": (cfg(["\toption P0_0 '101'", "\toption P1_0 '2002'"], ["\toption P0_0 '111'", "\toption P1_0 '2222'"]),
             None, "nothing", {}, ""),
    "partial_key": (cfg(["\toption P0_1 '95'"], ["\toption P1_1 '1999'"]), None, "added", {"transmit_power.P0_1": "95"}, ""),
    "partial_pl": (cfg(["\toption P0_2 '47'", "\toption P1_2 '990'"], ["\toption P0_0 '111'"]), None, "added",
                   {"transmit_power.P0_2": "47", "transmit_power.P1_2": "990"}, ""),
    "pair_from_defaults": (cfg(["\toption P0_0 '160'"]), None, "added", {"transmit_power.P0_0": "160"}, ""),
    "all_six": (cfg(["\toption P0_0 '111'", "\toption P1_0 '2222'", "\toption P0_1 '91'", "\toption P1_1 '1911'",
                     "\toption P0_2 '46'", "\toption P1_2 '956'"]), None, "added",
                {"transmit_power.P0_0": "111", "transmit_power.P1_0": "2222", "transmit_power.P0_1": "91",
                 "transmit_power.P1_1": "1911", "transmit_power.P0_2": "46", "transmit_power.P1_2": "956"}, ""),
    "quoting": (cfg(['\toption "P0_0" "112"', "\toption P1_0 2223", "\toption 'P0_1' '92.5'", '\toption P1_1 "1912"']),
                None, "added", {"transmit_power.P0_0": "112", "transmit_power.P1_0": "2223", "transmit_power.P0_1": "92.5",
                                "transmit_power.P1_1": "1912"}, ""),
    "no_transmitter_keys": (cfg(), None, "nothing", {}, ""),
    "stub": ("", None, "nothing", {}, ""),
    "unparsed_line": (cfg(["\toption P0_0 '111'", "\toption P1_0 '2222'"], extra="this is not uci\n"), None, "refused", {},
                      "unparsed_line"),
    "nul": (cfg(["\toption P0_0 '111'", "\toption P1_0 '2222'"]).replace("TxEnableDelay", "TxEnable\0Delay"), None,
            "refused", {}, "nul_byte"),
    "long_line": (cfg(["\toption P0_0 '111'", "\toption P1_0 '2222'"], extra="# " + "x" * 600 + "\n"), None, "refused", {},
                  "long_line"),
    "garbage_value": (cfg(["\toption P0_0 'abc'", "\toption P1_0 '2222'"]), None, "refused", {}, "value_not_plausible"),
    "trailing_value": (cfg(["\toption P0_0 '111uW'", "\toption P1_0 '2222'"]), None, "refused", {}, "value_not_plausible"),
    "negative": (cfg(["\toption P0_0 '-5'", "\toption P1_0 '2222'"]), None, "refused", {}, "value_not_plausible"),
    "zero": (cfg(["\toption P0_0 '0'", "\toption P1_0 '2222'"]), None, "refused", {}, "value_not_plausible"),
    "hex": (cfg(["\toption P0_0 '0x6f'", "\toption P1_0 '2222'"]), None, "refused", {}, "value_not_plausible"),
    "too_big": (cfg(["\toption P0_0 '111'", "\toption P1_0 '40000'"]), None, "refused", {}, "value_not_plausible"),
    "p0_ge_p1": (cfg(["\toption P0_0 '2222'", "\toption P1_0 '2222'"]), None, "refused", {}, "p0_not_below_p1"),
    "p0_ge_default_p1": (cfg(["\toption P0_0 '3500'"]), None, "refused", {}, "p0_not_below_p1"),
    "pair_incomplete": (cfg(["\toption P0_0 '111'"]), "\nconfig goi 'transmit_power'\n\toption P0_0 '170'\n", "refused", {},
                        "pair_incomplete"),
    "no_defaults": (cfg(["\toption P0_0 '111'", "\toption P1_0 '2222'"]), "-", "refused", {}, "no_goi_defaults"),
    "defaults_noeol": (cfg(["\toption P0_0 '111'", "\toption P1_0 '2222'"]),
                       "\nconfig goi 'transmit_power'\n\toption P0_0 '170'\n\toption P1_0 '3400'", "added",
                       {"transmit_power.P0_0": "111", "transmit_power.P1_0": "2222"}, ""),
}
VALUES_OF = {"111", "2222", "112", "2223", "92.5", "1912", "95", "47", "990", "160", "91", "1911", "46", "956"}


def write(p, s, mode="w"):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, mode) as f:
        f.write(s)


def host_norm(host, work, name, c, d):
    cp = os.path.join(work, "v", name + ".cfg")
    write(cp, c)
    if d == "-":
        dp = "-"
    else:
        dp = os.path.join(work, "v", name + ".def")
        write(dp, d)
    op = os.path.join(work, "v", name + ".ovl")
    if os.path.exists(op):
        os.unlink(op)
    p = subprocess.run([host, "--norm", cp, dp, op], capture_output=True, text=True)
    if p.returncode != 0:
        return None, None, p.stderr
    j = json.loads(p.stdout)
    ovl = open(op).read() if os.path.exists(op) else None
    return j, ovl, p.stderr


# ------------------------------------------------------------------------------------------------ plan.*
def group_plan(a, host, tag=""):
    defaults = open(a.defaults).read()
    for name, (c, d, verdict, added, why) in V.items():
        dd = defaults if d is None else d
        j, ovl, err = host_norm(host, a.work, tag + name, c, dd)
        if not check("plan%s.%s.ran" % (tag, name), j is not None, err[-300:] if err else ""):
            continue
        check("plan%s.%s.verdict" % (tag, name), j["verdict"] == verdict and j["why"] == why, j)
        got = {k: v for k, v in j["added"]}
        check("plan%s.%s.added" % (tag, name), got == added, (got, added))
        if verdict != "added":
            check("plan%s.%s.no_overlay" % (tag, name), ovl is None)
            continue
        if not check("plan%s.%s.overlay" % (tag, name), ovl is not None and ovl.startswith(dd)):
            continue
        tail = ovl[len(dd):]
        check("plan%s.%s.tail_shape" % (tag, name),
              re.fullmatch(r"\n?\n(#[^\n]*\n)+config goi 'transmit_power'\n(\toption P[01]_[012] '[^'\n]*'\n)+", tail) is not None,
              repr(tail[:300]))
        # the independent model: plain vs with the overlay — differ in exactly the added keys, holding the calibration's text
        plain, withn = merged(dd, c), merged(ovl, c)
        diff = {k for k in set(plain) | set(withn) if plain.get(k) != withn.get(k)}
        check("plan%s.%s.model_delta" % (tag, name), diff == set(added) and all(withn[k] == v for k, v in added.items()),
              (sorted(diff), {k: withn.get(k) for k in added}))
    # idempotence of the plan: same inputs, same overlay bytes
    c, d = V["misplaced"][0], defaults
    j1, o1, _ = host_norm(host, a.work, tag + "idem1", c, d)
    j2, o2, _ = host_norm(host, a.work, tag + "idem2", c, d)
    check("plan%s.idempotent" % tag, j1 == j2 and o1 == o2 and o1 is not None)


# ------------------------------------------------------------------------------------------------ doc.*
def group_doc(a, host, tag=""):
    defaults = open(a.defaults).read()
    c = V["misplaced"][0]
    cp, dp = os.path.join(a.work, "v", tag + "doc.cfg"), os.path.join(a.work, "v", tag + "doc.def")
    write(cp, c)
    write(dp, defaults)
    docs = {}
    for flag in (False, True):
        p = subprocess.run([host, "--cfg", cp, "--defaults", dp, "--source", "rootfs"] + (["--normaliser"] if flag else []),
                           capture_output=True, text=True)
        if not check("doc%s.ran.%s" % (tag, flag), p.returncode == 0, p.stderr[-300:]):
            return
        docs[flag] = json.loads(p.stdout)
    F = {f["id"]: f for f in docs[True]["fields"]}
    S = {f["id"]: f for f in docs[False]["fields"]}
    check("doc%s.normalised_fields" % tag, F["transmit_power.P0_0"]["from"] == "calibration" and
          F["transmit_power.P0_0"]["raw"] == "111" and F["transmit_power.P1_0"]["raw"] == "2222" and
          F["transmit_power.P0_0"]["wire"]["value"] == 111 and F["transmit_power.P1_0"]["wire"]["value"] == 2222,
          (F["transmit_power.P0_0"], F["transmit_power.P1_0"]))
    check("doc%s.stock_fields" % tag, S["transmit_power.P0_0"]["from"] == "default" and S["transmit_power.P0_0"]["raw"] == "170",
          S["transmit_power.P0_0"])
    others = [k for k in F if k not in ("transmit_power.P0_0", "transmit_power.P1_0") and F[k] != S[k]]
    check("doc%s.nothing_else" % tag, not others, others[:5])
    ign_n = {x["key"] for x in docs[True]["ignored"]}
    ign_s = {x["key"] for x in docs[False]["ignored"]}
    check("doc%s.ignored" % tag, "transmitter.P0_0" in ign_s and "transmitter.P0_0" not in ign_n and
          ign_s - ign_n == {"transmitter.P0_0", "transmitter.P1_0"}, (ign_s, ign_n))
    check("doc%s.block" % tag, docs[True]["normaliser"] == {"installed": True, "verdict": "added",
                                                           "added": ["transmit_power.P0_0", "transmit_power.P1_0"]} and
          docs[False]["normaliser"] == {"installed": False, "verdict": None, "added": []},
          (docs[True]["normaliser"], docs[False]["normaliser"]))
    # a refusal is modelled as a refusal: the stock view stays
    write(cp, V["p0_ge_p1"][0])
    p = subprocess.run([host, "--cfg", cp, "--defaults", dp, "--source", "rootfs", "--normaliser"], capture_output=True, text=True)
    d = json.loads(p.stdout) if p.returncode == 0 else {}
    F = {f["id"]: f for f in d.get("fields", [])}
    check("doc%s.refused" % tag, d.get("normaliser", {}).get("verdict") == "refused" and
          d["normaliser"].get("refused") == "p0_not_below_p1" and F["transmit_power.P0_0"]["from"] == "default",
          d.get("normaliser"))


# ------------------------------------------------------------------------------------------------ the box
def box(a, name):
    """a chroot holding stock2's uClibc libs + busybox, the vendor optic CLI, our omng, the shipped goi_defaults"""
    r = os.path.join(a.work, "box_" + name)
    if os.path.exists(r):
        shutil.rmtree(r)
    s2 = os.path.join(a.stock2, "rootfs")
    shutil.copytree(os.path.join(s2, "lib"), os.path.join(r, "lib"), symlinks=True)
    for d in ("bin", "usr/sbin", "usr/libexec/omci-ng", "etc/config", "etc/optic", "tmp", "dev"):
        os.makedirs(os.path.join(r, d), exist_ok=True)
    shutil.copy2(os.path.join(s2, "bin/busybox"), os.path.join(r, "bin/busybox"))
    for f in os.listdir(os.path.join(s2, "etc/optic")):
        if f.endswith(".csv") or f == "goi_age":
            shutil.copy2(os.path.join(s2, "etc/optic", f), os.path.join(r, "etc/optic", f))
    shutil.copy2(a.optic, os.path.join(r, "usr/sbin/optic"))
    shutil.copy2(a.omng, os.path.join(r, "usr/sbin/omng"))
    shutil.copy2(a.defaults, os.path.join(r, "etc/config/goi_defaults"))
    write(os.path.join(r, "dev/optic0"), "")
    return r


def run_box(r, script, strace=False, timeout=120):
    write(os.path.join(r, "t.sh"), script)
    env = dict(os.environ, QEMU_CPU="34Kf")
    env.pop("QEMU_STRACE", None)
    return image_box.run_root(r, ["/bin/busybox", "sh", "/t.sh"], kill_after=timeout, env=env, netns=False, host_devs=(),
                              raise_timeout=True)


def group_mips(a, host):
    defaults = open(a.defaults).read()
    r = box(a, "mips")
    gc = os.path.join(r, "etc/config/goi_config")
    gd = os.path.join(r, "etc/config/goi_defaults")
    # plan / overlay parity with the host
    for name in ("misplaced", "correct", "partial_pl", "p0_ge_p1", "quoting"):
        c = V[name][0]
        write(gc, c)
        j, ovl, _ = host_norm(host, a.work, "mp_" + name, c, defaults)
        p = run_box(r, "/usr/sbin/omng goi_normalise --overlay; echo rc=$?\n")
        want = (ovl or "") + "rc=%d\n" % (0 if j["verdict"] != "refused" else 1)
        if j["verdict"] == "refused":
            want = "goi_normalise: refused: %s %s; nothing changed, config_apply reads the files as they are\n" % (
                j["why"], j["why_key"]) + "rc=1\n"
        check("mips.overlay_parity.%s" % name, p.stdout == want, (p.stdout[-300:], want[-300:], p.stderr[-200:]))
    # read-only: no file changes, no value in the output, refusal rc 1, no goi_config rc 0
    c = V["misplaced"][0]
    write(gc, c)
    defaults = open(gd).read()
    p = run_box(r, "/usr/sbin/omng goi_normalise --plan; echo rc=$?\n")
    check("mips.plan", p.stdout.startswith("goi_normalise: would add ") and p.stdout.endswith("rc=0\n"), p.stdout)
    check("mips.files_unchanged", open(gc).read() == c and open(gd).read() == defaults)
    check("mips.no_value_in_output", not any(v in re.sub(r"rc=\d", "", p.stdout) for v in VALUES_OF), p.stdout)
    write(gc, V["p0_ge_p1"][0])
    p = run_box(r, "/usr/sbin/omng goi_normalise --plan; echo rc=$?\n")
    check("mips.refused", p.stdout.endswith("rc=1\n") and "refused:" in p.stdout and open(gd).read() == defaults, p.stdout)
    os.unlink(gc)
    p = run_box(r, "/usr/sbin/omng goi_normalise --plan; echo rc=$?\n")
    check("mips.no_goi_config", p.stdout.endswith("rc=0\n") and "nothing to add" in p.stdout, p.stdout)
    # W908 (#658 F-B): the boot applies the overlay in process — --bind / --unbind are gone (usage errors)
    p = run_box(r, "/usr/sbin/omng goi_normalise; echo rc=$?\n/usr/sbin/omng goi_normalise --bind; echo rc=$?\n"
                   "/usr/sbin/omng goi_normalise --unbind; echo rc=$?\n")
    check("mips.usage_and_bind_retired", p.stdout == "rc=2\nrc=2\nrc=2\n" and "unknown option '--bind'" in p.stderr, (p.stdout, p.stderr[-300:]))
    # what it touches: qemu -strace of --plan and --overlay — nothing written, nothing mounted
    write(gc, c)
    p = run_box(r, "QEMU_STRACE=1 /usr/sbin/omng goi_normalise --plan\nQEMU_STRACE=1 /usr/sbin/omng goi_normalise --overlay\n")
    tr = p.stderr + p.stdout
    opens = re.findall(r'open(?:at)?\((?:AT_FDCWD,)?"([^"]+)",([^)]*)\)', tr)
    wr = [f for f, fl in opens if re.search(r"O_WRONLY|O_RDWR|O_CREAT", fl)]
    check("mips.strace.ran", any("goi_config" in f for f, _ in opens), tr[-500:])
    check("mips.strace.read_only", not wr and "mount(" not in tr and not re.search(r"fw_env|/dev/mtd|uboot", tr), (wr, tr[-300:]))


# ------------------------------------------------------------------------------------------------ e2e.*
def group_e2e(a):
    r = box(a, "e2e")
    s = os.path.join(a.work, "shim")
    os.makedirs(s, exist_ok=True)
    fl = ["-std=gnu11", "-Os", "-nostdlib", "-shared", "-fPIC", "-mabicalls", "-mips32r2", "-mno-mips16", "-msoft-float",
          "-EB", "-mabi=32", "-fno-stack-protector", "-Wl,--hash-style=sysv"]
    write(os.path.join(s, "stub.c"), "void libmreal_stub(void) {}\n")
    p1 = subprocess.run([a.cc] + fl + ["-Wl,-soname,libmreal.so.0", "-o", os.path.join(s, "libmreal.so"),
                                       os.path.join(s, "stub.c")], capture_output=True, text=True)
    p2 = subprocess.run([a.cc] + fl + ["-Wl,-soname,libm.so.0", "-Wl,--no-as-needed", "-o", os.path.join(s, "libm.so.0"),
                                       os.path.join(HERE, "ioctl_dump_shim.c"), os.path.join(s, "libmreal.so")],
                        capture_output=True, text=True)
    if p1.returncode or p2.returncode:
        raise Broken("goi_normalise_test: BROKEN PROBE: the shim does not build: %s" % (p1.stderr + p2.stderr)[-400:])
    lib = os.path.join(r, "lib")
    real = os.path.realpath(os.path.join(lib, "libm.so.0"))
    os.unlink(os.path.join(lib, "libm.so.0"))
    os.symlink(os.path.basename(real), os.path.join(lib, "libmreal.so.0"))
    shutil.copy2(os.path.join(s, "libm.so.0"), os.path.join(lib, "libm.so.0"))
    gc = os.path.join(r, "etc/config/goi_config")

    def stream(bind):
        # bind: config_apply reads the overlay as goi_defaults — what the boot hands it in process (W908; a bind mount until then)
        sc = ("/usr/sbin/omng goi_normalise --overlay > /tmp/ovl && /bin/busybox [ -s /tmp/ovl ] && "
              "/bin/busybox cp /etc/config/goi_defaults /tmp/def.orig && /bin/busybox cp /tmp/ovl /etc/config/goi_defaults\n"
              if bind else "") + \
             "/usr/sbin/optic config_apply 2>&1 | /bin/busybox grep '^IOCTL '\n" + \
             ("/bin/busybox [ -s /tmp/def.orig ] && /bin/busybox cp /tmp/def.orig /etc/config/goi_defaults\n" if bind else "")
        p = run_box(r, sc)
        return [l.split() for l in p.stdout.splitlines() if l.startswith("IOCTL ")]

    cases = {"misplaced": V["misplaced"], "all_six": V["all_six"], "partial_pl": V["partial_pl"], "correct": V["correct"]}
    for name, (c, _d, _v, added, _w) in cases.items():
        write(gc, c)
        plain, withn = stream(False), stream(True)
        if not check("e2e.%s.captured" % name, len(plain) > 5 and any(x[1] == "8022cf02" for x in plain) and
                     [x[1] for x in plain] == [x[1] for x in withn], ([x[1] for x in plain], [x[1] for x in withn])):
            continue
        ok, bad = True, []
        for (_, cmd, *po), (_, _c2, *pn) in zip(plain, withn):
            po, pn = (po[0] if po else ""), (pn[0] if pn else "")
            if cmd != "8022cf02":
                if po != pn:
                    ok = False
                    bad.append(cmd)
                continue
            want = bytearray.fromhex(po)
            for k, v in added.items():
                m = re.fullmatch(r"transmit_power\.P([01])_([012])", k)
                off = (0x12 if m.group(1) == "0" else 0x18) + 2 * int(m.group(2))
                want[off:off + 2] = int(float(v)).to_bytes(2, "big")
            if bytes(want) != bytes.fromhex(pn):
                ok = False
                bad.append((cmd, po, pn))
        check("e2e.%s.only_p0p1_changed" % name, ok, bad[:3])
        if name == "correct":
            check("e2e.correct.identical", plain == withn)


# ------------------------------------------------------------------------------------------------ mutant.*
MUTANTS = [
    ("skip_present", "\t\t\tif (gd_find(&n_cfg, tp)) continue;                  /* the calibration already says it where the CLI looks */\n", ""),
    ("no_p0_p1_order", "\t\tif (v[0] >= v[1]) {", "\t\tif (0) {"),
    ("defaults_dropped", "\tsb_putn(&sb, def, def_len);\n\tif (def_len && def[def_len - 1] != '\\n') sb_putc(&sb, '\\n');\n",
     "\tsb_puts(&sb, \"\");\n"),
    ("used_not_marked", "\t\tif (kv) kv->used = true;\n", "\t\t(void)kv;\n"),
]


GD_HOST, GD_CORE_C = "build/host/gd_host", "src/goi_decode/gd_core.c"


def group_mutants(a):
    """each mutant's gd_host is THE MAKEFILE'S OWN command for build/host/gd_host (mutlib.compile_cmd) with gd_core.c swapped —
    never a file list of this test's (its copy missed co_goirec.c once, and no control linked)"""
    src = open(os.path.join(ROOT, GD_CORE_C)).read()
    try:
        base = mutlib.compile_cmd(ROOT, GD_HOST, GD_CORE_C)
    except mutlib.Broken as e:
        check("mutant.build_command", False, str(e)[-400:])
        return
    for name, old, new in MUTANTS:
        if not check("mutant.%s.applies" % name, src.count(old) == 1):
            continue
        d = os.path.join(a.work, "mut_" + name)
        os.makedirs(d, exist_ok=True)
        write(os.path.join(d, "gd_core.c"), src.replace(old, new))
        exe = os.path.join(d, "gd_host")
        try:
            mutlib.rebuild(ROOT, base, GD_HOST, {GD_CORE_C: os.path.join(d, "gd_core.c")}, exe)
            err = ""
        except mutlib.Broken as e:
            err = str(e)
        if not check("mutant.%s.builds" % name, not err, err[-400:]):
            continue
        before = len(FAILS)
        devnull = open(os.devnull, "w")
        old_stdout, sys.stdout = sys.stdout, devnull
        try:
            group_plan(a, exe, tag="_m_" + name)
            group_doc(a, exe, tag="_m_" + name)
        finally:
            sys.stdout = old_stdout
        caught = FAILS[before:]
        del FAILS[before:]
        if check("mutant.%s.caught" % name, len(caught) > 0, "the plan/doc groups passed on the mutant"):
            print("     (%d checks failed on it, first: %s)" % (len(caught), ", ".join(caught[:3])))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", required=True)
    ap.add_argument("--omng", required=True)
    ap.add_argument("--optic", required=True)
    ap.add_argument("--stock2", required=True)
    ap.add_argument("--defaults", required=True)
    ap.add_argument("--cc", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--mutants", action="store_true")
    a = ap.parse_args()
    try:
        for f in (a.host, a.omng, a.optic, a.defaults, a.cc, os.path.join(a.stock2, "rootfs/lib/libc.so.0"),
                  os.path.join(a.stock2, "rootfs/bin/busybox")):
            if not os.path.exists(f):
                raise Broken("goi_normalise_test: BROKEN PROBE: missing %s" % f)
        os.makedirs(a.work, exist_ok=True)
        try:
            image_box.precheck()
        except image_box.BoxBroken as e:
            raise Broken("goi_normalise_test: BROKEN PROBE: the image box: %s" % e)
        group_plan(a, a.host)
        group_doc(a, a.host)
        group_mips(a, a.host)
        group_e2e(a)
        if a.mutants:
            group_mutants(a)
    except Broken as e:
        print(e)
        return 2
    except subprocess.TimeoutExpired as e:
        print("goi_normalise_test: BROKEN PROBE: timeout %s" % e)
        return 2
    print("goi_normalise_test: %d failed" % len(FAILS) if FAILS else "goi_normalise_test: all passed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
