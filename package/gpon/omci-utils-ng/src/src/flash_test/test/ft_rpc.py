#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""ft_rpc.py — luci.gpon's FLASH-TEST block (rpcd flash_test_plan / flash_test_start / flash_test_status / slot_verify_start /
slot_verify_result) in the TARGET's ucode under qemu (W840, TASKS #638 steps 5-6).

    ft_rpc.py --plugin <luci.gpon> --acl <luci-app-gpon.json> --root <rootfs with usr/bin/ucode> [--qemu Q] --work <dir>
              [--mutants]

The WHOLE plugin is loaded (loadfile(...)()['luci.gpon'].<method>.call), its FLASH-TEST-PATHS lines pointed at a STUB applet (a
shell script run through the target's busybox) that logs its argv and answers per verb: a canned flash_test document with the rc
the real program gives (plan 0/3, run 0, status 0/4/5/1 + "null"), garbage, a document of another tool, a sleep past the
timeout; slot_verify writes a canned document. Checks (named rpc.*):
  argv          plan / start pass `--slot S --patterns P` (defaults free / full) after `plan --json` / `run --go --background --json`
  doc_passed    plan's and start's reply IS the applet's document (a refused plan too: rc 3 is an answer, not an error)
  status        rc 0 finished · 4 running · 5 died · 1 + "null" none — each with its document
  start_confirm flash_test_start without confirm "erase" (absent, another word) -> {error:'bad_args'}, the applet not run
  bad_args      slots, patterns, compare paths outside the fixed sets (a shell metacharacter, a path with "..", a subdirectory,
                a number) -> {error:'bad_args'}, the applet not run
  no_injection  the metacharacter payloads (`touch <case>/INJECTED`, harmless) left no marker
  timeout / garbage / wrong_tool   -> {error:'timeout'|'failed'}
  sv_cycle      slot_verify_start -> {started:true}, the applet ran as `slot_verify --slot S --json [--compare F]` (F the job's
                own name for the upload), then
                slot_verify_result -> {state:'done', doc}; a second start while the .tmp is fresh -> {error:'busy'}; a
                result with no file -> {state:'none'}
  sv_compare_owned  the compare job read the page's upload (SV_COMPARE, the one path accepted) and removed it when it ended
  acl           flash_test_start is granted under WRITE only; the four others under READ only
rc 0 pass · 1 a check failed / a mutant survived · 2 BROKEN PROBE (no ucode/qemu/root, a block marker missing)
LIMITS: the methods are called directly (not through rpcd: gate 2kk's runtime half covers rpcd's argument typing); the stub is
not the real applet (ft_sbx.py and sv_test.py cover the programs); time() has 1 s resolution: the timeout case uses
FT_TIMEOUT = 2 with a 6 s sleep.
"""
import argparse, json, os, re, shutil, subprocess, sys, time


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

# W909 (TASKS #658, W903 F3): luci.gpon's on-demand blocks (this test's among them) live in ONE module beside the plugin
# (root/usr/share/ucode/luci/gpon_tools.uc, the plugin's TOOLS_LIB). The test works on both as one text (TOOLS_SEP between: its
# block and PATHS lines are found wherever they live) and writes them back as a pair, the plugin's TOOLS_LIB pointed at the copy.
TOOLS_SEP = "\n// @@ luci.gpon TOOLS module @@\n"


def plugin_text(plugin):
    t = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(plugin)), "../../ucode/luci/gpon_tools.uc"))
    p = open(plugin, encoding="utf-8").read()
    return p + TOOLS_SEP + open(t, encoding="utf-8").read() if os.path.isfile(t) else p


def write_plugin(text, path):
    if TOOLS_SEP in text:
        p, t = text.split(TOOLS_SEP, 1)
        open(path + ".tools.uc", "w", encoding="utf-8").write(t)
        p, n = re.subn(r"^const TOOLS_LIB = [^\n]*;$", lambda m: "const TOOLS_LIB = %s;" % json.dumps(path + ".tools.uc"), p, flags=re.M)
        if n != 1:
            raise RuntimeError("the plugin's TOOLS_LIB line is not exactly once")
        text = p
    open(path, "w", encoding="utf-8").write(text)
    return path

MARK = ("// FLASH-TEST-BEGIN", "// FLASH-TEST-END")
PATHS = ("// FLASH-TEST-PATHS BEGIN", "// FLASH-TEST-PATHS END")
FAILS = []
QUIET = [False]
INJECTED = set()
CMP = {}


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


def ftdoc(tool="flash_test", state="idle", refused=()):
    return {"schema": "omci-ng/1", "tool": tool, "version": "stub", "pid": 1,
            "flash_test": {"version": 1, "mode": "plan", "state": state, "verdict": "plan", "refused": list(refused)},
            "uptime_s": 0, "updated_s": 0}


def svdoc():
    return {"schema": "omci-ng/1", "tool": "slot_verify", "version": "stub", "pid": 1,
            "slot_verify": {"version": 1, "verdict": "intact"}, "uptime_s": 0, "updated_s": 0}


STUB = r'''#!/bin/sh
echo "$*" >> %(d)s/calls.log
m=$(cat %(d)s/mode 2>/dev/null)
case "$1" in
slot_verify) [ "$5" = --compare ] && cat "$6" > %(d)s/cmp_seen; cat %(d)s/sv.json; exit 0 ;;
esac
case "$m" in
sleep) sleep 6; echo '{}' ;;
garbage) echo 'not json at all' ;;
wrongtool) cat %(d)s/wrong.json ;;
refused) cat %(d)s/refused.json; exit 3 ;;
running) cat %(d)s/answer.json; exit 4 ;;
died) cat %(d)s/answer.json; exit 5 ;;
none) echo null; exit 1 ;;
*) cat %(d)s/answer.json ;;
esac
'''

# (name, method, args, stub mode, FT_TIMEOUT)
CASES = [
    ("plan_default", "flash_test_plan", {}, "ok", 10),
    ("plan_args", "flash_test_plan", {"slot": "1", "patterns": "quick"}, "ok", 10),
    ("plan_list", "flash_test_plan", {"slot": "0", "patterns": "55,aa,prng"}, "ok", 10),
    ("plan_refused", "flash_test_plan", {}, "refused", 10),
    ("start_default", "flash_test_start", {"confirm": "erase"}, "ok", 10),
    ("start_args", "flash_test_start", {"slot": "free", "patterns": "00", "confirm": "erase"}, "ok", 10),
    ("start_no_confirm", "flash_test_start", {"slot": "free"}, "ok", 10),
    ("start_bad_confirm", "flash_test_start", {"slot": "free", "confirm": "yes"}, "ok", 10),
    ("status_finished", "flash_test_status", {}, "ok", 10),
    ("status_running", "flash_test_status", {}, "running", 10),
    ("status_died", "flash_test_status", {}, "died", 10),
    ("status_none", "flash_test_status", {}, "none", 10),
    ("bad_slot_shell", "flash_test_start", {"slot": "1; touch @D@/INJECTED #", "confirm": "erase"}, "ok", 10),
    ("bad_pat_shell", "flash_test_plan", {"patterns": "full; touch @D@/INJECTED #"}, "ok", 10),
    ("bad_pat_word", "flash_test_plan", {"patterns": "ff"}, "ok", 10),
    ("bad_slot_type", "flash_test_plan", {"slot": 1}, "ok", 10),
    ("bad_slot_running", "flash_test_start", {"slot": "running", "confirm": "erase"}, "ok", 10),
    ("timeout", "flash_test_plan", {}, "sleep", 2),
    ("garbage", "flash_test_start", {"confirm": "erase"}, "garbage", 10),
    ("wrongtool", "flash_test_plan", {}, "wrongtool", 10),
    ("sv_start", "slot_verify_start", {"slot": "free"}, "ok", 10),
    ("sv_start_cmp", "slot_verify_start", {"slot": "0", "compare": "@D@/pp_compare.bin"}, "ok", 10),
    ("sv_bad_cmp_other", "slot_verify_start", {"compare": "/tmp/fw.bin"}, "ok", 10),
    ("sv_bad_cmp_dots", "slot_verify_start", {"compare": "/tmp/../etc/shadow"}, "ok", 10),
    ("sv_bad_cmp_dir", "slot_verify_start", {"compare": "/tmp/a/b.bin"}, "ok", 10),
    ("sv_bad_cmp_shell", "slot_verify_start", {"compare": "/tmp/x;touch @D@/INJECTED #"}, "ok", 10),
    ("sv_bad_slot", "slot_verify_start", {"slot": "2"}, "ok", 10),
    ("sv_result_none", "slot_verify_result", {"slot": "1"}, "ok", 10),
]

UC = r'''
import { readfile } from 'fs';
const RES = {};
for (let c in CASES) {
	let r;
	try {
		const M = loadfile(c[1])()['luci.gpon'];
		const out = M[c[3]].call({ args: c[4] });
		let after = null;
		if (c[5])
			after = M[c[5]].call({ args: c[6] });
		r = { out: out, after: after, calls: readfile(c[2] + '/calls.log') ?? '' };
	} catch (e) { r = { exception: '' + e }; }
	RES[c[0]] = r;
}
print(sprintf("%J\n", RES));
'''


def block_of(src):
    i, j = src.find(MARK[0]), src.find(MARK[1])
    return None if i < 0 or j < 0 or j < i else src[i:j + len(MARK[1])]


def ucode_run(a, specs, script):
    open(script, "w").write("'use strict';\nconst CASES = %s;\n%s" % (json.dumps(specs), UC))
    ucode = os.path.join(a.root, "usr/bin/ucode")
    env = dict(os.environ, QEMU_CPU=os.environ.get("QEMU_CPU", "34Kf"))
    p = subprocess.run([shutil.which(a.qemu), "-cpu", "34Kf", "-L", a.root] + qemu_target.args(a.root) + [ucode, "-L", os.path.join(a.root, "usr/lib/ucode"),
                        script], capture_output=True, text=True, timeout=600, env=env)
    try:
        return json.loads(p.stdout)
    except ValueError:
        raise Broken("ft_rpc: BROKEN PROBE: the ucode run printed no result: rc %d %s" % (p.returncode, p.stderr[-400:]))


def run(a, full, work, block=None):
    CMP.clear()
    orig = block_of(full)
    if orig is None:
        raise Broken("ft_rpc: BROKEN PROBE: the FLASH-TEST block markers are missing (is the W840 inner patch applied?)")
    src = full if block is None else full.replace(orig, block)
    i, j = src.find(PATHS[0]), src.find(PATHS[1])
    if i < 0 or j < 0:
        raise Broken("ft_rpc: BROKEN PROBE: FLASH-TEST-PATHS markers missing")
    if os.path.isdir(work):
        shutil.rmtree(work)
    os.makedirs(work)
    specs = []
    for name, meth, args, mode, tmo in CASES:
        d = os.path.join(work, name)
        os.makedirs(os.path.join(d, "run"))
        open(os.path.join(d, "mode"), "w").write(mode + "\n")
        open(os.path.join(d, "answer.json"), "w").write(json.dumps(ftdoc()) + "\n")
        open(os.path.join(d, "refused.json"), "w").write(json.dumps(ftdoc(state="refused", refused=["starts_target"])) + "\n")
        open(os.path.join(d, "wrong.json"), "w").write(json.dumps(ftdoc("uboot_inspect")) + "\n")
        open(os.path.join(d, "sv.json"), "w").write(json.dumps(svdoc()) + "\n")
        stub = os.path.join(d, "stub")
        open(stub, "w").write(STUB % {"d": d})
        os.chmod(stub, 0o755)
        open(os.path.join(d, "pp_compare.bin"), "w").write("FIRMWARE\n")
        paths = "%s\nconst FT_BIN = %s;\nconst FT_TIMEOUT = %d;\nconst SV_DIR = %s;\nconst SV_TIMEOUT = 20;\nconst SV_COMPARE = %s;\n" % (
            PATHS[0], json.dumps(stub), tmo, json.dumps(os.path.join(d, "run")), json.dumps(os.path.join(d, "pp_compare.bin")))
        pp = os.path.join(d, "luci.gpon")
        write_plugin(src[:i] + paths + src[j:], pp)
        args = {k: (v.replace("@D@", d) if isinstance(v, str) else v) for k, v in args.items()}
        specs.append([name, pp, d, meth, args, None, None])
    res = ucode_run(a, specs, os.path.join(work, "t1.uc"))
    # the slot_verify cycle: wait for the detached job, then the result (and a second start while a .tmp is fresh: busy)
    for name in ("sv_start", "sv_start_cmp"):
        d = os.path.join(work, name)
        slot = "free" if name == "sv_start" else "0"
        fin = os.path.join(d, "run", "slot_verify.%s.json" % slot)
        for _ in range(100):
            if os.path.exists(fin):
                break
            time.sleep(0.1)
        if name == "sv_start_cmp":
            # W1034 F4: the job read the upload under its own name and removed it — the page may be gone by then
            seen = os.path.join(d, "cmp_seen")
            CMP.update(seen=open(seen).read() if os.path.exists(seen) else None,
                       left=sorted(p for p in (os.path.join(d, "pp_compare.bin"), fin[:-len(".json")] + ".json.compare")
                                   if os.path.exists(p)))
    for s in specs:
        if s[0] in ("sv_start", "sv_start_cmp"):
            s[3], s[4], s[5], s[6] = "slot_verify_result", {"slot": "free" if s[0] == "sv_start" else "0"}, None, None
    busy_d = os.path.join(work, "sv_start")
    open(os.path.join(busy_d, "run", "slot_verify.1.json.tmp"), "w").write("")
    specs2 = [s for s in specs if s[0] in ("sv_start", "sv_start_cmp")] + [
        ["sv_busy", specs[0][1].replace("plan_default", "sv_start"), busy_d, "slot_verify_start", {"slot": "1"}, None, None]]
    specs2[-1][1] = os.path.join(busy_d, "luci.gpon")
    res2 = ucode_run(a, specs2, os.path.join(work, "t2.uc"))
    for k, v in res2.items():
        res[k + ("" if k == "sv_busy" else "/result")] = v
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
    check("rpc.argv", calls("plan_default") == "flash_test plan --json --slot free --patterns full" and
          calls("plan_args") == "flash_test plan --json --slot 1 --patterns quick" and
          calls("plan_list") == "flash_test plan --json --slot 0 --patterns 55,aa,prng" and
          calls("start_default") == "flash_test run --go --background --json --slot free --patterns full" and
          calls("start_args") == "flash_test run --go --background --json --slot free --patterns 00",
          {n: calls(n) for n in ("plan_default", "plan_args", "plan_list", "start_default", "start_args")})
    check("rpc.doc_passed", out("plan_default") == ftdoc() and out("start_default") == ftdoc() and
          out("plan_refused") == ftdoc(state="refused", refused=["starts_target"]), (out("plan_default"), out("plan_refused")))
    check("rpc.status", out("status_finished") == {"state": "finished", "doc": ftdoc()} and
          out("status_running") == {"state": "running", "doc": ftdoc()} and out("status_died") == {"state": "died", "doc": ftdoc()}
          and out("status_none") == {"state": "none", "doc": None},
          {n: out(n) for n in ("status_finished", "status_running", "status_died", "status_none")})
    bad = ("bad_slot_shell", "bad_pat_shell", "bad_pat_word", "bad_slot_type", "bad_slot_running", "sv_bad_cmp_dots",
           "sv_bad_cmp_dir", "sv_bad_cmp_shell", "sv_bad_cmp_other", "sv_bad_slot")
    check("rpc.bad_args", all(out(n) == {"error": "bad_args"} and calls(n) == "" for n in bad), {n: (out(n), calls(n)) for n in bad})
    check("rpc.no_injection", not INJECTED, "a shell ran the injected command of: %s" % sorted(INJECTED))
    # W1034 F6: the erase carries its confirm word
    nc = ("start_no_confirm", "start_bad_confirm")
    check("rpc.start_confirm", all(out(n) == {"error": "bad_args"} and calls(n) == "" for n in nc), {n: (out(n), calls(n)) for n in nc})
    check("rpc.timeout", out("timeout").get("error") == "timeout", out("timeout"))
    check("rpc.garbage", out("garbage").get("error") == "failed", out("garbage"))
    check("rpc.wrong_tool", out("wrongtool").get("error") == "failed", out("wrongtool"))
    r1, r2 = (res.get("sv_start/result") or {}).get("out"), (res.get("sv_start_cmp/result") or {}).get("out")
    check("rpc.sv_cycle", out("sv_start") == {"started": True} and out("sv_start_cmp") == {"started": True} and
          calls("sv_start/result") == "slot_verify --slot free --json" and
          re.match(r"^slot_verify --slot 0 --json --compare \S+/run/slot_verify\.0\.json\.compare$", calls("sv_start_cmp/result")) and
          r1 == {"state": "done", "doc": svdoc()} and r2 == {"state": "done", "doc": svdoc()} and
          out("sv_result_none") == {"state": "none", "doc": None}, (out("sv_start"), calls("sv_start/result"), calls("sv_start_cmp/result"), r1))
    check("rpc.sv_busy", (res.get("sv_busy") or {}).get("out") == {"error": "busy"}, res.get("sv_busy"))
    check("rpc.sv_compare_owned", CMP.get("seen") == "FIRMWARE\n" and CMP.get("left") == [], CMP)


def static_checks(a, full):
    acl = json.load(open(a.acl))["luci-app-gpon"]
    rd, wr = acl["read"]["ubus"]["luci.gpon"], acl["write"]["ubus"]["luci.gpon"]
    check("rpc.acl", "flash_test_start" in wr and "flash_test_start" not in rd and
          all(m in rd and m not in wr for m in ("flash_test_plan", "flash_test_status", "slot_verify_start", "slot_verify_result")))
    blk = block_of(full) or ""
    code = "\n".join(l for l in blk.splitlines() if not l.lstrip().startswith("//"))
    bad = [x for x in ("fw_setenv", "mtd ", "writefile", "unlink(", "rename(", "system(") if x in code]
    # W909 (TASKS #658, W903 F12): processes only through the plugin's EXEC block — omng_doc for the foreground verbs (fixed
    # argv, every word shell-quoted by exec_argv), spawn_bg for slot_verify's background line — no popen of the block's own
    procs = re.findall(r"\b(popen|system)\s*\(", code)
    calls = re.findall(r"\b(omng_doc|exec_argv|spawn_bg)\(", code)
    check("rpc.static", not procs and sorted(calls) == ["omng_doc", "spawn_bg"] and not bad, {"bad": bad, "procs": procs, "calls": calls})


MUTANTS = [
    ("index(FT_SLOTS, s) < 0 ||", "", "rpc.bad_args"),
    # judged by the injection MARKER: the unchecked slot AND exec_argv without its quoting — the payload reaches a shell (W909)
    ((("index(FT_SLOTS, s) < 0 ||", ""),
      ("@full:\tfor (let a in (args ?? []))\n\t\tcmd += ' ' + shellquote(a);", "\tfor (let a in (args ?? []))\n\t\tcmd += ' ' + a;")),
     None, "rpc.no_injection"),
    ("!match(p, /^(quick|full|(00|55|aa|addr|prng)(,(00|55|aa|addr|prng)){0,5})$/))", "false)", "rpc.bad_args"),
    ("compare != null && compare !== SV_COMPARE", "false", "rpc.bad_args"),
    ("; %s; rm -f %s; mv -f %s %s', SV_COMPARE, own, job, own, tmp, fin)", "; %s; mv -f %s %s', SV_COMPARE, own, job, tmp, fin)",
     "rpc.sv_compare_owned"),
    ("const s = (slot == null) ? 'free' : slot, p = (patterns == null) ? 'full' : patterns;",
     "const s = slot ?? '', p = patterns ?? '';", "rpc.argv"),
    ("verb == 'start' ? [ 'run', '--go', '--background', '--json', ...a ] : [ 'plan', '--json', ...a ]", "[ 'plan', '--json', ...a ]",
     "rpc.argv"),
    ("@full:d.tool == tool && type(d[tool]) == 'object') ? d : null;", "type(d) == 'object') ? d : null;", "rpc.wrong_tool"),
    (" || (verb == 'start' && confirm !== 'erase')", "", "rpc.start_confirm"),
    ("(r.rc == 4) ? 'running' : (r.rc == 5) ? 'died' : 'finished'", "(r.rc == 4) ? 'running' : 'finished'", "rpc.status"),
    ("\tif (sv_running(s, stat(tmp)))\n\t\treturn { error: 'busy' };\n", "", "rpc.sv_busy"),   # W854's mono() clock (sv_running)
    ("{ error: r.timed_out ? 'timeout' : 'failed', rc: r.rc };\n\treturn r.d;", "{ error: 'failed', rc: r.rc };\n\treturn r.d;",
     "rpc.timeout"),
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
        print("ft_rpc: BROKEN PROBE: no %s or no %s/usr/bin/ucode" % (a.qemu, a.root))
        return 2
    full = plugin_text(a.plugin)
    try:
        evaluate(run(a, full, a.work))
        static_checks(a, full)
        if FAILS:
            print("ft_rpc: %d failed: %s" % (len(FAILS), " ".join(FAILS)))
            return 1
        if a.mutants:
            orig = block_of(full)
            survived = []
            for needle, repl, want in MUTANTS:
                # W909: "@full:" = a needle in the WHOLE plugin (the EXEC block's omng_doc / exec_argv, which the block
                # calls); a tuple of (needle, replacement) pairs = one mutant made of several changes
                mfull, mblk = full, orig
                for n, r in (needle if isinstance(needle, tuple) else ((needle, repl),)):
                    whole = n.startswith("@full:")
                    n = n[6:] if whole else n
                    if (mfull if whole else mblk).count(n) != 1 or (whole and orig.count(n)):
                        print("ft_rpc: BROKEN PROBE: mutant needle %r occurs %d times" % (n, (mfull if whole else mblk).count(n)))
                        return 2
                    if whole:
                        mfull = mfull.replace(n, r)
                    else:
                        mblk = mblk.replace(n, r)
                mfull = mfull.replace(orig, mblk)
                needle = " + ".join(x[0] for x in needle) if isinstance(needle, tuple) else needle
                del FAILS[:]
                QUIET[0] = True
                evaluate(run(a, mfull, os.path.join(a.work, "mut")))
                QUIET[0] = False
                ok = want in FAILS
                print("%s mutant %-50s -> %s" % ("ok  " if ok else "FAIL", needle[:50].replace("\n", " "),
                                                 want if ok else "survived (%s)" % FAILS))
                if not ok:
                    survived.append(needle)
            del FAILS[:]
            if survived:
                print("ft_rpc: %d mutant(s) survived" % len(survived))
                return 1
    except Broken as e:
        print(str(e))
        return 2
    print("ft_rpc: all checks passed%s" % (" (+ %d mutants caught)" % len(MUTANTS) if a.mutants else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
