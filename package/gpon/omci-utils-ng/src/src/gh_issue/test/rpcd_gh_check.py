#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""rpcd_gh_check.py -- rpcd luci.gpon's GH block (TASKS #764, W1274) run in the image's ucode under qemu against a FAKE gh_issue:
the glue between the report form and the backend, not GitHub.

    rpcd_gh_check.py --plugin PATH/luci.gpon --rootfs ROOT_LANTIQ --work DIR

The plugin is copied with its GH-PATHS line pointed at the work dir (BIN_GH = a shell fake that records its arguments and its
input file and answers a canned JSON) and loaded as rpcd loads it (loadfile, the methods table); each method is called with an
rpcd-like request. Checks: gh_status is gh_issue's answer verbatim (the send's job is gh_issue's: the plugin adds nothing,
TASKS #777 R2); gh_preview hands gh_issue `submit --dry-run --input F` with the form's input (kind, comment, details, report)
and removes its temp dir; gh_send hands gh_issue `<action> --detach --input F` (consent true only with the form's consent: true)
and passes gh_issue's answer on — the start, or its refusal (consent-missing, busy) — and removes its temp dir; gh_reachable
bounds its timeout; gh_login_* / gh_logout pass the verbs on.
Exit 0 pass · 1 a check failed · 2 BROKEN PROBE (no qemu / image ucode / the plugin's GH-PATHS block moved).
LIMITS: rpcd itself, the ACL and the session are not involved (gate_rpc_args.py --runtime and the LuCI suites are); the fake
answers what the test tells it, so gh_issue's own behaviour is gh_issue_test.py's.
"""
import argparse, json, os, re, shutil, subprocess, sys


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
import qemu_target  # noqa: E402

FAILS = []


def check(name, cond, detail=""):
    print(("ok   " if cond else "FAIL ") + name + ("" if cond else ": " + str(detail)[:600]))
    if not cond:
        FAILS.append(name)


FAKE = """#!/bin/sh
W=%(w)s
echo "$@" >> $W/argv.log
case "$1" in
  submit|fallback) for a in "$@"; do [ "$prev" = "--input" ] && cp "$a" $W/input.$1.json; prev=$a; done ;;
esac
cat $W/answer.json
exit 0
"""

DRIVER = r"""
const M = loadfile(ARGV[0])()['luci.gpon'];
const req = json(ARGV[2]);
const r = M[ARGV[1]].call({ args: req });
print(sprintf('%J\n', r));
"""


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--plugin", required=True)
    ap.add_argument("--rootfs", required=True)
    ap.add_argument("--work", required=True)
    a = ap.parse_args()
    ucode = os.path.join(a.rootfs, "usr/bin/ucode")
    if not shutil.which("qemu-mips-static") or not os.path.isfile(ucode):
        print("BROKEN PROBE: no qemu-mips-static or no image ucode at %s" % ucode)
        return 2
    w = os.path.abspath(a.work)
    shutil.rmtree(w, ignore_errors=True)
    os.makedirs(w)
    # the qemu prefix: the image's loader, libraries, ucode modules and ucode — COPIES (never the build tree as the prefix: a guest
    # write to a path the prefix holds would land in it) and no /tmp, /etc or /bin, so the plugin's temp dirs, the job dir and the
    # fake (run by the host's sh through popen) see the same host paths
    root = os.path.join(w, "root")
    for sub in ("lib", "usr/lib"):
        shutil.copytree(os.path.join(a.rootfs, sub), os.path.join(root, sub), symlinks=True,
                        ignore=lambda d, names: [n for n in names if not (n.endswith(".so") or ".so." in n or n == "ucode" or
                                                                         d.endswith("/ucode"))])
    os.makedirs(os.path.join(root, "usr/bin"))
    shutil.copy2(ucode, os.path.join(root, "usr/bin/ucode"))
    ucode = os.path.join(root, "usr/bin/ucode")
    src = open(a.plugin).read()
    blk = re.search(r"// GH-PATHS BEGIN\n(.*?)// GH-PATHS END\n", src, re.S)
    if not blk:
        print("BROKEN PROBE: the plugin has no GH-PATHS block")
        return 2
    paths = "const BIN_GH = '%s/gh_issue';\n" % w
    open(os.path.join(w, "luci.gpon"), "w").write(src[:blk.start(1)] + paths + src[blk.end(1):])
    open(os.path.join(w, "gh_issue"), "w").write(FAKE % {"w": w})
    os.chmod(os.path.join(w, "gh_issue"), 0o755)
    open(os.path.join(w, "drv.uc"), "w").write(DRIVER)

    def answer(obj):
        open(os.path.join(w, "answer.json"), "w").write(json.dumps(obj) + "\n")

    def call(method, args=None):
        cmd = ["qemu-mips-static", "-cpu", "34Kf", "-L", root] + qemu_target.args(root) + \
              [ucode, "-L", os.path.join(root, "usr/lib/ucode/*.so"), os.path.join(w, "drv.uc"), os.path.join(w, "luci.gpon"),
               method, json.dumps(args or {})]
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
        try:
            return json.loads(p.stdout.strip().split("\n")[-1])
        except (ValueError, IndexError):
            return {"_raw": p.stdout[-400:], "_err": p.stderr[-800:]}

    def argv():
        try:
            return open(os.path.join(w, "argv.log")).read().splitlines()
        except OSError:
            return []

    st_ans = {"ok": True, "code": "status", "logged_in": False, "configured": True,
              "job": {"running": True, "action": "submit", "result": None}}
    answer(st_ans)
    r = call("gh_status")
    check("gh_status", r == st_ans and argv()[-1:] == ["status"], r)

    answer({"ok": True, "code": "dry-run", "title": "[Bug] x"})
    form = {"kind": "bug", "comment": "No DHCP", "details": {"country": "PT", "isp": "", "ont": "HG8245H", "olt_maker": ""},
            "report": True}
    r = call("gh_preview", form)
    inp = json.load(open(os.path.join(w, "input.submit.json"))) if os.path.exists(os.path.join(w, "input.submit.json")) else {}
    check("gh_preview", r.get("code") == "dry-run" and argv()[-1].startswith("submit --dry-run --input /tmp/luci-gpon-ghpre.") and
          inp.get("comment") == "No DHCP" and inp.get("details") == {"country": "PT", "isp": None, "ont": "HG8245H", "olt_maker": None}
          and inp.get("report") is True and inp.get("consent") is False, "%r %r %r" % (r, argv()[-1:], inp))
    check("gh_preview_tmp_removed", not [d for d in os.listdir("/tmp") if d.startswith("luci-gpon-ghpre.")], os.listdir("/tmp"))

    refusal = {"ok": False, "code": "consent-missing", "error": "the owner's consent is missing"}
    answer(refusal)
    r = call("gh_send", dict(form, action="submit", consent=False))
    inp = json.load(open(os.path.join(w, "input.submit.json")))
    check("gh_send_no_consent", r == refusal and argv()[-1].startswith("submit --detach --input /tmp/luci-gpon-ghsend.") and
          inp.get("consent") is False, "%r %r %r" % (r, argv()[-1:], inp))

    started = {"ok": True, "code": "started", "started": True, "action": "submit"}
    answer(started)
    r = call("gh_send", dict(form, action="submit", consent=True))
    inp = json.load(open(os.path.join(w, "input.submit.json")))
    check("gh_send_started", r == started and argv()[-1].startswith("submit --detach --input /tmp/luci-gpon-ghsend.") and
          inp.get("consent") is True and inp.get("comment") == "No DHCP", "%r %r %r" % (r, argv()[-1:], inp))
    check("gh_send_tmp_removed", not [d for d in os.listdir("/tmp") if d.startswith("luci-gpon-ghsend.")], os.listdir("/tmp"))
    busy = {"ok": False, "code": "busy", "error": "another report is being sent"}
    answer(busy)
    r = call("gh_send", dict(form, action="submit", consent=True))
    check("gh_send_busy", r == busy, r)

    answer(dict(started, action="fallback"))
    r = call("gh_send", dict(form, action="fallback", consent=True))
    inp = json.load(open(os.path.join(w, "input.fallback.json"))) if os.path.exists(os.path.join(w, "input.fallback.json")) else {}
    check("gh_send_fallback", r.get("started") is True and argv()[-1].startswith("fallback --detach --input ") and
          inp.get("consent") is False, "%r %r" % (r, inp))
    n0 = len(argv())
    r = call("gh_send", dict(form, action="frob"))
    check("gh_send_bad_action", r.get("ok") is False and len(argv()) == n0, r)

    answer({"ok": True, "code": "reachable", "reachable": False, "stage": "route"})
    call("gh_reachable", {"timeout_s": 99})
    check("gh_reachable_bounded", argv()[-1] == "reachable --timeout 6", argv()[-1:])
    for m, want in (("gh_login_start", "login start"), ("gh_login_poll", "login poll"), ("gh_logout", "logout")):
        answer({"ok": True, "code": "x"})
        r = call(m)
        check(m, r.get("code") == "x" and argv()[-1] == want, "%r %r" % (r, argv()[-1:]))
    answer({"ok": True, "code": "status"})
    os.unlink(os.path.join(w, "gh_issue"))
    r = call("gh_status")
    check("gh_status_not_installed", r.get("ok") is False and "not installed" in (r.get("error") or ""), r)
    print("%d failed: %s" % (len(FAILS), " ".join(FAILS)) if FAILS else "all passed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
