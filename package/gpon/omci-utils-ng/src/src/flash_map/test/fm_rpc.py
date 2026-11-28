#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""fm_rpc.py — luci.gpon's FLASH-MAP block (the GPON › Flash page's rpcd methods) in the TARGET's ucode under qemu (W950).

    fm_rpc.py --plugin <luci.gpon> --acl <luci-app-gpon.json> --root <rootfs with usr/bin/ucode> [--qemu Q] --work <dir> [--mutants]

The WHOLE plugin is loaded (its TOOLS module beside it, ft_rpc.py's plugin_text / write_plugin), the FLASH-MAP-PATHS lines pointed
at a STUB applet (a shell script run by the target's busybox) that logs its argv and answers per case: a canned flash_map
document with the rc the real program gives, garbage, another tool's document, a sleep past the timeout. Checks (named rpc.*):
  argv          every method's exact argv (`flash_map show --json`, `copy plan --json [--no-settings]`, `copy run --go --background
                --json`, `layout plan --json --boundary N|--factory|--single`, `status --json`, `backup --plan --json`)
  doc_passed    the applet's document is the answer (a refused plan / start too: rc 3 is an answer)
  status        rc 0 finished · 4 running · 5 died · 1 + "null" none
  backup_plan   { plan, exec: the cgi-exec command, filename: ma5671a-flash-<date>.tar }
  bad_args      a start without its confirm word, a settings that is not a bool, a boundary not a multiple of 64 / outside the
                flash / a string, two layouts at once, none, an unknown part, a shell payload — {error:'bad_args'}, the applet NOT run
  no_injection  the payloads (`touch <case>/INJECTED`) left no marker
  timeout / garbage / wrong_tool   -> {error:'timeout'|'failed'}
  acl           the two starts under WRITE only, the six others under READ only; cgi-io exec under READ (cgi-io checks it as
                read), the backup commands (the full one and one per part, no pattern) under WRITE only, exactly those
  static        the block runs processes only through omng_doc (no popen / system / fw_setenv / mtd / writefile)
  slot_switch   (W1039) slot_switch refuses without confirm "switch" before config_onu runs, and answers config_onu switch's rc 1
                (a flash job holds the slots) as that — the method's text with slot_state / exec_argv / run stubbed
  slot_names    the plugin's slot_names() (behind slot, slot_switch, uboot_state, slot_inspect — the one reader of the layout,
                W1353) on five /proc/mtd tables: image0 / image1 running, a moved boundary, the single-slot layout (image0 runs,
                no other slot, single = true) at two sizes; with each slot's mtd device
rc 0 pass · 1 a check failed / a mutant survived · 2 BROKEN PROBE.
LIMITS: methods called directly, not through rpcd (gate 2kk covers rpcd's typing); the stub is not the applet (fm_sbx.py is);
cgi-io's exec itself is not run here (its ACL match is: the grant strings are compared exactly).
"""
import argparse, json, os, re, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "flash_test", "test"))
from ft_rpc import plugin_text, write_plugin  # noqa: E402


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

MARK = ("// FLASH-MAP-BEGIN", "// FLASH-MAP-END")
PATHS = ("// FLASH-MAP-PATHS BEGIN", "// FLASH-MAP-PATHS END")
FAILS, QUIET, INJECTED = [], [False], set()
EXEC = "/usr/sbin/omng flash_map backup"


class Broken(Exception):
    pass


def check(name, cond, detail=""):
    if not cond:
        FAILS.append(name)
        if not QUIET[0]:
            print("FAIL %s %s" % (name, str(detail)[:600]))
    elif not QUIET[0]:
        print("ok   %s" % name)
    return cond


def fmdoc(tool="flash_map", body=None):
    return {"schema": "omci-ng/1", "tool": tool, "version": "stub", "pid": 1,
            "flash_map": body if body is not None else {"map": None, "job": {"state": "idle", "refused": []}},
            "uptime_s": 0, "updated_s": 0}


PLAN = {"backup": {"parts": [{"name": "uboot_env", "file": "uboot_env.bin", "offset": 262144, "size": 524288, "live": False}],
                   "tar_bytes": 1, "layout": "two", "command": EXEC}}

STUB = r'''#!/bin/sh
echo "$*" >> %(d)s/calls.log
m=$(cat %(d)s/mode 2>/dev/null)
case "$m" in
sleep) sleep 6; echo '{}' ;;
garbage) echo 'not json at all' ;;
wrongtool) cat %(d)s/wrong.json ;;
refused) cat %(d)s/answer.json; exit 3 ;;
running) cat %(d)s/answer.json; exit 4 ;;
died) cat %(d)s/answer.json; exit 5 ;;
none) echo null; exit 1 ;;
*) cat %(d)s/answer.json ;;
esac
'''

# (name, method, args, stub mode, timeout, answer body)
CASES = [
    ("map", "flash_map", {}, "ok", 10, None),
    ("copy_plan", "flash_copy_plan", {}, "ok", 10, None),
    ("copy_plan_ns", "flash_copy_plan", {"settings": False}, "ok", 10, None),
    ("copy_plan_refused", "flash_copy_plan", {}, "refused", 10, None),
    ("copy_start", "flash_copy_start", {"confirm": "copy"}, "ok", 10, None),
    ("copy_start_ns", "flash_copy_start", {"confirm": "copy", "settings": False}, "ok", 10, None),
    ("copy_start_refused", "flash_copy_start", {"confirm": "copy"}, "refused", 10, None),
    ("layout_plan_b", "flash_layout_plan", {"boundary_kib": 9216}, "ok", 10, None),
    ("layout_plan_f", "flash_layout_plan", {"factory": True}, "ok", 10, None),
    ("layout_plan_s", "flash_layout_plan", {"single": True}, "ok", 10, None),
    ("layout_start_s", "flash_layout_start", {"single": True, "confirm": "layout"}, "ok", 10, None),
    ("layout_start_b", "flash_layout_start", {"boundary_kib": 8192, "confirm": "layout"}, "ok", 10, None),
    ("status_finished", "flash_job_status", {}, "ok", 10, None),
    ("status_running", "flash_job_status", {}, "running", 10, None),
    ("status_died", "flash_job_status", {}, "died", 10, None),
    ("status_none", "flash_job_status", {}, "none", 10, None),
    ("backup_plan", "flash_backup_plan", {}, "ok", 10, PLAN),
    # bad arguments: the applet must not run
    ("bad_copy_noconfirm", "flash_copy_start", {}, "ok", 10, None),
    ("bad_copy_confirm", "flash_copy_start", {"confirm": "layout"}, "ok", 10, None),
    ("bad_copy_settings", "flash_copy_start", {"confirm": "copy", "settings": "no"}, "ok", 10, None),
    ("bad_plan_settings", "flash_copy_plan", {"settings": 0}, "ok", 10, None),
    ("bad_layout_none", "flash_layout_plan", {}, "ok", 10, None),
    ("bad_layout_two", "flash_layout_plan", {"factory": True, "single": True}, "ok", 10, None),
    ("bad_layout_unaligned", "flash_layout_plan", {"boundary_kib": 9217}, "ok", 10, None),
    ("bad_layout_low", "flash_layout_plan", {"boundary_kib": 768}, "ok", 10, None),
    ("bad_layout_high", "flash_layout_plan", {"boundary_kib": 16384}, "ok", 10, None),
    ("bad_layout_string", "flash_layout_plan", {"boundary_kib": "9216; touch @D@/INJECTED #"}, "ok", 10, None),
    ("bad_layout_float", "flash_layout_plan", {"boundary_kib": 9216.5}, "ok", 10, None),
    ("bad_layout_noconfirm", "flash_layout_start", {"single": True}, "ok", 10, None),
    ("bad_layout_flag", "flash_layout_start", {"single": "true", "confirm": "layout"}, "ok", 10, None),
    ("timeout", "flash_map", {}, "sleep", 2, None),
    ("garbage", "flash_copy_start", {"confirm": "copy"}, "garbage", 10, None),
    ("wrongtool", "flash_layout_plan", {"single": True}, "wrongtool", 10, None),
]
BAD = [c[0] for c in CASES if c[0].startswith("bad_")]

UC = r'''
import { readfile } from 'fs';
const RES = {};
for (let c in CASES) {
	let r;
	try {
		const M = loadfile(c[1])()['luci.gpon'];
		const out = M[c[3]].call({ args: c[4] });
		r = { out: out, calls: readfile(c[2] + '/calls.log') ?? '' };
	} catch (e) { r = { exception: '' + e }; }
	RES[c[0]] = r;
}
print(sprintf("%J\n", RES));
'''


def block_of(src):
    i, j = src.find(MARK[0]), src.find(MARK[1])
    return None if i < 0 or j < 0 or j < i else src[i:j + len(MARK[1])]


def run(a, full, work, block=None):
    orig = block_of(full)
    if orig is None:
        raise Broken("fm_rpc: BROKEN PROBE: the FLASH-MAP block markers are missing (is the W950 inner patch applied?)")
    src = full if block is None else full.replace(orig, block)
    i, j = src.find(PATHS[0]), src.find(PATHS[1])
    if i < 0 or j < 0:
        raise Broken("fm_rpc: BROKEN PROBE: FLASH-MAP-PATHS markers missing")
    if os.path.isdir(work):
        shutil.rmtree(work)
    os.makedirs(work)
    specs = []
    for name, meth, args, mode, tmo, body in CASES:
        d = os.path.join(work, name)
        os.makedirs(d)
        open(os.path.join(d, "mode"), "w").write(mode + "\n")
        open(os.path.join(d, "answer.json"), "w").write(json.dumps(fmdoc(body=body)) + "\n")
        open(os.path.join(d, "wrong.json"), "w").write(json.dumps(fmdoc("flash_test")) + "\n")
        stub = os.path.join(d, "stub")
        open(stub, "w").write(STUB % {"d": d})
        os.chmod(stub, 0o755)
        paths = "%s\nconst FM_BIN = %s;\nconst FM_TIMEOUT = %d;\n" % (PATHS[0], json.dumps(stub), tmo)
        pp = write_plugin(src[:i] + paths + src[j:], os.path.join(d, "luci.gpon"))
        args = {k: (v.replace("@D@", d) if isinstance(v, str) else v) for k, v in args.items()}
        specs.append([name, pp, d, meth, args])
    script = os.path.join(work, "t.uc")
    open(script, "w").write("'use strict';\nconst CASES = %s;\n%s" % (json.dumps(specs), UC))
    ucode = os.path.join(a.root, "usr/bin/ucode")
    env = dict(os.environ, QEMU_CPU=os.environ.get("QEMU_CPU", "34Kf"))
    p = subprocess.run([shutil.which(a.qemu), "-cpu", "34Kf", "-L", a.root] + qemu_target.args(a.root) + [ucode, "-L", os.path.join(a.root, "usr/lib/ucode"),
                        script], capture_output=True, text=True, timeout=900, env=env)
    try:
        res = json.loads(p.stdout)
    except ValueError:
        raise Broken("fm_rpc: BROKEN PROBE: the ucode run printed no result: rc %d %s" % (p.returncode, p.stderr[-400:]))
    INJECTED.clear()
    INJECTED.update(n for n, _pp, d, *_ in specs if os.path.exists(os.path.join(d, "INJECTED")))
    return res


def evaluate(res):
    def out(n):
        return (res.get(n) or {}).get("out") or {}

    def calls(n):
        return ((res.get(n) or {}).get("calls") or "").strip()
    exc = {n: r["exception"] for n, r in res.items() if isinstance(r, dict) and "exception" in r}
    check("rpc.no_exception", not exc, exc)
    want = {"map": "flash_map show --json", "copy_plan": "flash_map copy plan --json",
            "copy_plan_ns": "flash_map copy plan --json --no-settings",
            "copy_start": "flash_map copy run --go --background --json",
            "copy_start_ns": "flash_map copy run --go --background --json --no-settings",
            "layout_plan_b": "flash_map layout plan --json --boundary 9216", "layout_plan_f": "flash_map layout plan --json --factory",
            "layout_plan_s": "flash_map layout plan --json --single",
            "layout_start_s": "flash_map layout run --go --background --json --single",
            "layout_start_b": "flash_map layout run --go --background --json --boundary 8192",
            "status_finished": "flash_map status --json", "backup_plan": "flash_map backup --plan --json"}
    got = {n: calls(n) for n in want}
    check("rpc.argv", got == want, {n: (got[n], want[n]) for n in want if got[n] != want[n]})
    check("rpc.doc_passed", out("map") == fmdoc() and out("copy_plan") == fmdoc() and out("copy_plan_refused") == fmdoc() and
          out("copy_start_refused") == fmdoc() and out("layout_start_s") == fmdoc(), (out("map"), out("copy_plan_refused")))
    check("rpc.status", out("status_finished") == {"state": "finished", "doc": fmdoc()} and
          out("status_running") == {"state": "running", "doc": fmdoc()} and out("status_died") == {"state": "died", "doc": fmdoc()}
          and out("status_none") == {"state": "none", "doc": None},
          {n: out(n) for n in ("status_finished", "status_running", "status_died", "status_none")})
    bp = out("backup_plan")
    check("rpc.backup_plan", bp.get("plan") == PLAN["backup"] and bp.get("exec") == EXEC and
          re.match(r"^ma5671a-flash-\d{8}-\d{4}\.tar$", bp.get("filename") or "") is not None, bp)
    check("rpc.bad_args", all(out(n) == {"error": "bad_args"} and calls(n) == "" for n in BAD),
          {n: (out(n), calls(n)) for n in BAD if out(n) != {"error": "bad_args"} or calls(n)})
    check("rpc.no_injection", not INJECTED, sorted(INJECTED))
    check("rpc.timeout", out("timeout").get("error") == "timeout", out("timeout"))
    check("rpc.garbage", out("garbage").get("error") == "failed", out("garbage"))
    check("rpc.wrong_tool", out("wrongtool").get("error") == "failed", out("wrongtool"))


SLOT_TABLES = {
    "image0": [("uboot", 0x40000), ("uboot_env", 0x80000), ("linux", 0x740000), ("kernel", 0x1f0000), ("image1", 0x800000)],
    "image1": [("uboot", 0x40000), ("uboot_env", 0x80000), ("image0", 0x740000), ("linux", 0x800000), ("rootfs", 0x500000)],
    "moved": [("uboot", 0x40000), ("uboot_env", 0x80000), ("linux", 0x840000), ("image1", 0x700000)],
    "single": [("uboot", 0x40000), ("uboot_env", 0x80000), ("linux", 0xF40000), ("kernel", 0x1f0000), ("rootfs_data", 0x8b0000)],
    # W1353 (TASKS #792 U2): the single-slot layout is known by its NAMES, never by a size (a smaller flash's "linux")
    "single_other_size": [("uboot", 0x40000), ("uboot_env", 0x80000), ("linux", 0x740000), ("kernel", 0x1f0000)],
}
# [current, other, single, devs (the mtd of slot 0, of slot 1 — gpon_tools' slot_inspect reads them, W1353)]
SLOT_WANT = {"image0": ["image0", "image1", False, ["mtd2", "mtd4"]], "image1": ["image1", "image0", False, ["mtd2", "mtd3"]],
             "moved": ["image0", "image1", False, ["mtd2", "mtd3"]], "single": ["image0", None, True, ["mtd2", None]],
             "single_other_size": ["image0", None, True, ["mtd2", None]]}


def slot_names_check(a, full, work):
    """luci.gpon's slot_names() (the slot / slot_switch / uboot_state source) on five /proc/mtd tables: the single-slot layout
    runs image0 with no other slot (W950)"""
    plug = full.split("\n// @@ luci.gpon TOOLS module @@\n")[0]
    m = re.search(r"^function slot_names\(\) \{\n.*?^\}\n", plug, re.M | re.S)
    if not m:
        check("rpc.slot_names", False, "slot_names() not found")
        return
    os.makedirs(work, exist_ok=True)
    prog = "'use strict';\nimport { readfile, stat } from 'fs';\nconst RES = {};\n"
    for k, rows in SLOT_TABLES.items():
        p = os.path.join(work, "mtd." + k)
        open(p, "w").write("dev:    size   erasesize  name\n" + "".join('mtd%d: %08x 00010000 "%s"\n' % (i, s, n) for i, (n, s) in enumerate(rows)))
        fn = m.group(0).replace("function slot_names()", "function slot_names_%s()" % k).replace("'/proc/mtd'", json.dumps(p))
        fn = fn.replace("'/rom/etc'", json.dumps(work))
        prog += fn + "RES[%s] = slot_names_%s();\n" % (json.dumps(k), k)
    prog += "print(sprintf('%J\\n', RES));\n"
    sp = os.path.join(work, "slots.uc")
    open(sp, "w").write(prog)
    p = subprocess.run([shutil.which(a.qemu), "-cpu", "34Kf", "-L", a.root] + qemu_target.args(a.root) + [os.path.join(a.root, "usr/bin/ucode"), "-L",
                        os.path.join(a.root, "usr/lib/ucode"), sp],
                       capture_output=True, text=True, timeout=120)
    try:
        res = json.loads(p.stdout)
    except ValueError:
        check("rpc.slot_names", False, p.stderr[-300:])
        return
    got = {k: [v.get("current"), v.get("other"), v.get("single"), v.get("devs")] for k, v in res.items()}
    check("rpc.slot_names", got == SLOT_WANT and all(v["flash"] is True for v in res.values()), got)


SW_CASES = [  # (name, args, config_onu switch's rc, the answer's ok, a word of its error, config_onu run)
    ("no_confirm", {}, 0, False, 'confirm must be "switch"', False),
    ("bad_confirm", {"confirm": "yes"}, 0, False, 'confirm must be "switch"', False),
    ("busy", {"confirm": "switch"}, 1, False, "flash job", True),
    ("done", {"confirm": "switch"}, 0, True, None, True),
]


def slot_switch_check(a, full, work, plug_override=None):
    """luci.gpon slot_switch (W1039, W1034 F5 / F6): the confirm word "switch" before anything runs; config_onu switch's rc 1 (a
    flash job holds the slots) answered as such, not as "committed_image is still …". The method's own text, run in the target
    ucode with slot_state / exec_argv stubbed (the other slot bootable; fw_printenv, through exec_argv since W1220, reads the commit
    config_onu made)"""
    plug = plug_override if plug_override is not None else full.split("\n// @@ luci.gpon TOOLS module @@\n")[0]
    m = re.search(r"^\tslot_switch: \{\n.*?^\t\},\n", plug, re.M | re.S)
    e = re.search(r"^function envmap\(text\) \{\n.*?^\}\n", plug, re.M | re.S)
    if not m or not e:
        return ["slot_switch or envmap not found"]
    os.makedirs(work, exist_ok=True)
    prog = "'use strict';\nconst BIN_CONFIG_ONU = '/usr/sbin/config_onu';\nlet RC = 0, RAN = false;\n" + e.group(0) + r"""
function slot_state() { return { flash: true, single: false, other_ok: true, current: 'image0', other: 'image1' }; }
function exec_argv(bin, args, o) {
	if (bin == '/usr/sbin/fw_printenv')   // W1220: the method reads the commit through exec_argv (fw_printenv committed_image)
		return { rc: 0, out: 'committed_image=' + ((RAN && RC == 0) ? '1' : '0') + '\n', err: '', timed_out: false };
	RAN = (bin == BIN_CONFIG_ONU && args[0] == 'switch'); return { rc: RC, out: '', err: '', timed_out: false };
}
const M = {
""" + m.group(0) + "};\nconst RES = {};\n"
    for name, args, rc, _ok, _w, _ran in SW_CASES:
        prog += "RC = %d; RAN = false; RES[%s] = { out: M.slot_switch.call({ args: %s }), ran: RAN };\n" % (rc, json.dumps(name), json.dumps(args))
    prog += "print(sprintf('%J\\n', RES));\n"
    sp = os.path.join(work, "switch.uc")
    open(sp, "w").write(prog)
    p = subprocess.run([shutil.which(a.qemu), "-cpu", "34Kf", "-L", a.root] + qemu_target.args(a.root) + [os.path.join(a.root, "usr/bin/ucode"), "-L",
                        os.path.join(a.root, "usr/lib/ucode"), sp], capture_output=True, text=True, timeout=120)
    try:
        res = json.loads(p.stdout)
    except ValueError:
        return ["the ucode run printed nothing: %s" % p.stderr[-300:]]
    bad = []
    for name, _a, _rc, ok, word, ran in SW_CASES:
        r = res.get(name) or {}
        o = r.get("out") or {}
        if bool(o.get("ok")) != ok or (word and word not in str(o.get("error"))) or bool(r.get("ran")) != ran:
            bad.append("%s: %s" % (name, r))
    return bad


def static_checks(a, full):
    acl = json.load(open(a.acl))["luci-app-gpon"]
    rd, wr = acl["read"]["ubus"]["luci.gpon"], acl["write"]["ubus"]["luci.gpon"]
    reads = ("flash_map", "flash_copy_plan", "flash_layout_plan", "flash_job_status", "flash_backup_plan")
    writes = ("flash_copy_start", "flash_layout_start")
    check("rpc.acl", all(m in rd and m not in wr for m in reads) and all(m in wr and m not in rd for m in writes),
          (rd, wr))
    rf, wf = acl["read"].get("file", {}), acl["write"].get("file", {})
    exec_grants = sorted(k for k, v in list(rf.items()) + list(wf.items()) if "exec" in v)
    # W1034 F7: cgi-io checks its exec endpoint as (cgi-io, exec, read) (cgi-io main.c) — the grant is under read; the commands
    # (file, CMD, exec) under write only, exact strings (rpcd fnmatch()es an ACL object: a pattern admits any tail)
    want = sorted([EXEC] + [EXEC + " --part " + p for p in ("uboot_env", "uboot", "image0", "image1")])
    check("rpc.acl_exec", exec_grants == want and all(k in wf for k in exec_grants) and not any(c in k for k in exec_grants for c in "*?[") and
          "exec" in acl["read"].get("cgi-io", []) and "exec" not in acl["write"].get("cgi-io", []), (exec_grants, acl["read"].get("cgi-io")))
    blk = block_of(full) or ""
    code = "\n".join(l for l in blk.splitlines() if not l.lstrip().startswith("//"))
    bad = [x for x in ("fw_setenv", "mtd ", "writefile", "unlink(", "rename(", "system(", "spawn_bg(") if x in code]
    procs = re.findall(r"\b(popen|system)\s*\(", code)
    calls = set(re.findall(r"\b(omng_doc|exec_argv|spawn_bg)\(", code))
    check("rpc.static", not procs and calls == {"omng_doc"} and not bad, {"bad": bad, "procs": procs, "calls": calls})
    # every method of the block is in the plugin's methods table and its TOOLS stubs
    plug = full.split("\n// @@ luci.gpon TOOLS module @@\n")[0]
    missing = [m for m in reads + writes if not re.search(r"^\t%s: \{" % m, plug, re.M) or "tools_call('%s', a)" % m not in plug]
    check("rpc.wired", not missing, missing)


MUTANTS = [
    ("if (confirm !== 'copy' || !fm_settings_ok(settings))", "if (!fm_settings_ok(settings))", "rpc.bad_args"),
    ("if (type(k) != 'int' || k <= 768 || k >= 16384 || k % 64)", "if (k <= 768 || k >= 16384)", "rpc.bad_args"),
    ((("if (type(k) != 'int' || k <= 768 || k >= 16384 || k % 64)", "if (false)"),
      ("@full:\tfor (let a in (args ?? []))\n\t\tcmd += ' ' + shellquote(a);", "\tfor (let a in (args ?? []))\n\t\tcmd += ' ' + a;")),
     None, "rpc.no_injection"),
    ("if ((has_b ? 1 : 0) + (fac ? 1 : 0) + (sgl ? 1 : 0) != 1)", "if ((has_b ? 1 : 0) + (fac ? 1 : 0) + (sgl ? 1 : 0) == 0)", "rpc.bad_args"),
    ("if (w == null || (a ?? {}).confirm !== 'layout')", "if (w == null)", "rpc.bad_args"),
    ("[ 'copy', 'run', '--go', '--background', '--json',", "[ 'copy', 'run', '--go', '--json',", "rpc.argv"),
    ("settings === false ? [ '--no-settings' ] : []) ]));", "[]) ]));", "rpc.argv"),
    ("(r.rc == 4) ? 'running' : (r.rc == 5) ? 'died' : 'finished'", "(r.rc == 4) ? 'running' : 'finished'", "rpc.status"),
    ("return fm_answer(fm_doc([ 'show', '--json' ]));", "return fm_doc([ 'show', '--json' ]).d;", "rpc.timeout"),
    ("const FM_EXEC = '/usr/sbin/omng flash_map backup';", "const FM_EXEC = '/usr/sbin/omng flash_map backup --raw';", "rpc.backup_plan"),
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--plugin", required=True)
    ap.add_argument("--acl", required=True)
    ap.add_argument("--root", required=True)
    ap.add_argument("--qemu", default="qemu-mips-static")
    ap.add_argument("--work", required=True)
    ap.add_argument("--mutants", action="store_true")
    a = ap.parse_args()
    a.work = os.path.abspath(a.work)
    if not shutil.which(a.qemu) or not os.path.isfile(os.path.join(a.root, "usr/bin/ucode")):
        print("fm_rpc: BROKEN PROBE: no %s or no %s/usr/bin/ucode" % (a.qemu, a.root))
        return 2
    full = plugin_text(a.plugin)
    try:
        evaluate(run(a, full, a.work))
        static_checks(a, full)
        slot_names_check(a, full, os.path.join(a.work, "slots"))
        sw = slot_switch_check(a, full, os.path.join(a.work, "switch"))
        check("rpc.slot_switch", not sw, sw)
        if FAILS:
            print("fm_rpc: %d failed: %s" % (len(FAILS), " ".join(FAILS)))
            return 1
        if a.mutants:
            orig = block_of(full)
            survived = []
            for needle, repl, want in MUTANTS:
                mfull, mblk = full, orig
                for n, r in (needle if isinstance(needle, tuple) else ((needle, repl),)):
                    whole = n.startswith("@full:")
                    n = n[6:] if whole else n
                    if (mfull if whole else mblk).count(n) != 1 or (whole and orig.count(n)):
                        print("fm_rpc: BROKEN PROBE: mutant needle %r occurs %d times" % (n, (mfull if whole else mblk).count(n)))
                        return 2
                    if whole:
                        mfull = mfull.replace(n, r)
                    else:
                        mblk = mblk.replace(n, r)
                mfull = mfull.replace(orig, mblk)
                label = " + ".join(x[0] for x in needle) if isinstance(needle, tuple) else needle
                del FAILS[:]
                QUIET[0] = True
                evaluate(run(a, mfull, os.path.join(a.work, "mut")))
                static_checks(a, mfull)
                QUIET[0] = False
                ok = want in FAILS
                print("%s mutant %-50s -> %s" % ("ok  " if ok else "FAIL", label[:50].replace("\n", " "),
                                                 want if ok else "survived (%s)" % FAILS))
                if not ok:
                    survived.append(label)
            del FAILS[:]
            # slot_switch is a method, not in the block: its two rules mutated in the plugin's text
            plug = full.split("\n// @@ luci.gpon TOOLS module @@\n")[0]
            for n, r in (("if ((req.args ?? {}).confirm !== 'switch')", "if (false)"), ("if (sw.rc == 1)", "if (false)")):
                if plug.count(n) != 1:
                    print("fm_rpc: BROKEN PROBE: slot_switch mutant needle %r occurs %d times" % (n, plug.count(n)))
                    return 2
                ok = bool(slot_switch_check(a, full, os.path.join(a.work, "mut_switch"), plug.replace(n, r)))
                print("%s mutant %-50s -> %s" % ("ok  " if ok else "FAIL", n[:50], "rpc.slot_switch" if ok else "survived"))
                if not ok:
                    survived.append(n)
            if survived:
                print("fm_rpc: %d mutant(s) survived" % len(survived))
                return 1
    except Broken as e:
        print(str(e))
        return 2
    print("fm_rpc: all checks passed%s" % (" (+ %d mutants caught)" % len(MUTANTS) if a.mutants else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
