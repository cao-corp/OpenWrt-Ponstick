#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""gh_issue_test.py -- the GitHub issue backend (TASKS #764, W1274) run for real: the image's dynamic gh_issue under qemu, the
image's own libubox / libustream-ssl / mbedtls, against a LOCAL fake GitHub (fake_github.py) with a throwaway CA.

    gh_issue_test.py --prog build/mips/gh_issue --rootfs ROOT_LANTIQ --pem PINNED_PEM --work DIR [-k NAME]
    gh_issue_test.py --mutants --make-vars 'TOOLCHAIN=... TARGET_STAGING=...' --rootfs ... --pem ... --work DIR

HOW: the script re-runs itself inside `unshare -rn` (a user + network namespace of its own: root there, so the fake binds 443 on
a loopback no other program sees; nothing leaves the laptop). A sandbox root holds the image's loader and libraries, an
/etc/hosts naming github.com and api.github.com as 127.0.0.1 (qemu reads the guest's /etc through its -L prefix), the
throwaway CA as the pinned roots file and a release file with the client ID and the repository; $OMNG_GH_ROOT points the
program's own files there. Wrap it in port_scoping/scripts/host_guard.sh (make test-gh_issue does not: run the make under it).

CHECKS (each one a name; -k runs one): the refusals (no route, no DNS, an untrusted certificate, a certificate of the trusted CA
for ANOTHER host — the request must never reach it, an expired one, a silent server, no login, no consent, a bad input), the
device flow (the interval honoured with no request, pending, slow_down lengthening it, ok, denied, expired, a verification URL
off github.com refused), the token (0600, in no answer, no stderr, no request but the API's Authorization; the device-flow calls
carry none), submit (a secret gist with README / details / INDEX / the report in parts that decode to the archive's bytes, the
issue linking it with no line detail in its text, a consent report never sent, 401 forgets the login, an issue refusal deletes
the gist), THE REPORT JUDGE (report_judge, r684 part RV1: only an archive whose OWN INDEX.txt says "masked" goes — a consent
archive under a no-consent logger, a wait for a new report that ran out (an old file of either kind not sent in its place), the
preview, eleven archives that do not say it (layout, no line, garbled, the first line says included, not gzip, cut short), and a
no-consent archive renamed over a consent one right after the program opened it (inotify): refused, nothing of it uploaded), the dry run (and its by-hand route), the fallback (URL length, the cut, no detail in it), logout, the consent
sentence, THE JOB (TASKS #777 R2: --detach answers at once and the answer lands in status.job; a second send while one runs is
busy; a job whose holder vanished reads "stopped"; a --detach refusal starts nothing), a multi-MB gist to a SLOW reader, and the
pinned roots (the fingerprints, the recorded GitHub chains verify against the file).
THE LIBRARIES (W1281): the image's own /bin/uclient-fetch on its libuclient + libustream-ssl — a certificate for another host
receives no request (+ a control that does), a caller-set Content-Length goes without chunked framing (+ the chunked control),
a 2 MB upload to a slow reader completes byte for byte. --libs DIR replaces the image's two .so files (a before/after proof of
the package patches, or a run before the image is rebuilt with them).
MUTANTS: each security clause of the source, mutated, must make a named check fail.
Exit: 0 all pass · 1 a check failed · 2 BROKEN PROBE (no qemu / unshare / openssl / rootfs).
"""
import argparse
import base64
import hashlib
import io
import json
import os
import shutil
import subprocess
import sys
import tarfile
import time

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, HERE)
import fake_github as fg  # noqa: E402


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

CLIENT_ID = "Ov23lim3zMZaPHRAA2FP"
REPO = "metal-stress/peter-pon-openwrt-falcon"
# the pinned roots (gh_issue_ca.pem): SHA-256 fingerprints, measured 2026-11-15 (W1274 §3)
PINNED = {
    "4FF460D54B9C86DABFBCFC5712E0400D2BED3FBC4D4FBDAA86E06ADCD2A9AD7A": "USERTrust ECC Certification Authority",
    "E793C9B02FD8AA13E21C31228ACCB08119643B749C898964B1746D46C3D4CBD2": "USERTrust RSA Certification Authority",
    "CB3CCBB76031E5E0138F8DD39A23F9DE47FFC35E43C1144CEA27D46A5AB1CB5F": "DigiCert Global Root G2",
}
CHAIN_DATE = "1794700800"   # 2026-11-15 00:00 UTC: the day the fixtures' chains were recorded (openssl verify -attime)

FAILS = []
OUTPUTS = []     # every stdout + stderr of the program (the token must be in none)


def check(name, cond, detail=""):
    print(("ok   " if cond else "FAIL ") + name + ("" if cond else ": " + detail))
    if not cond:
        FAILS.append(name)
    return cond


def sh(*a, **kw):
    return subprocess.run(list(a), check=True, capture_output=True, text=True, **kw)


# ------------------------------------------------------------------------------------------- certificates
def make_pki(d):
    os.makedirs(d, exist_ok=True)

    def ossl(*a):
        sh("openssl", *a)

    def ca(name):
        ossl("req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes", "-days", "30", "-subj",
             "/CN=" + name, "-keyout", f"{d}/{name}.key", "-out", f"{d}/{name}.pem",
             "-addext", "basicConstraints=critical,CA:TRUE", "-addext", "keyUsage=critical,keyCertSign,cRLSign")

    def leaf(name, ca_name, sans, days="20", start=None, end=None):
        ossl("req", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes", "-subj", "/CN=" + sans[0],
             "-keyout", f"{d}/{name}.key", "-out", f"{d}/{name}.csr")
        ext = f"{d}/{name}.ext"
        open(ext, "w").write("subjectAltName=" + ",".join("DNS:" + s for s in sans) + "\nbasicConstraints=CA:FALSE\n"
                             "extendedKeyUsage=serverAuth\n")
        args = ["x509", "-req", "-in", f"{d}/{name}.csr", "-CA", f"{d}/{ca_name}.pem", "-CAkey", f"{d}/{ca_name}.key",
                "-CAcreateserial", "-out", f"{d}/{name}.pem", "-extfile", ext]
        if start:
            args += ["-not_before", start, "-not_after", end]
        else:
            args += ["-days", days]
        ossl(*args)

    ca("testca")
    ca("otherca")
    leaf("good", "testca", ["github.com", "api.github.com"])
    leaf("untrusted", "otherca", ["github.com", "api.github.com"])
    leaf("otherhost", "testca", ["evil.example"])
    leaf("expired", "testca", ["github.com", "api.github.com"], start="20200101000000Z", end="20200201000000Z")
    return d


# ------------------------------------------------------------------------------------------- the sandbox
class Box:
    def __init__(self, args, work):
        self.args, self.work = args, work
        self.root = os.path.join(work, "root")
        self.prog = args.prog

    def build(self, pki):
        r, src = self.root, self.args.rootfs
        if os.path.isdir(r):
            shutil.rmtree(r)
        for sub in ("lib", "usr/lib", "etc", "usr/share/omci-ng", "var/run", "tmp/sysinfo"):
            os.makedirs(os.path.join(r, sub), exist_ok=True)
        for f in os.listdir(os.path.join(src, "lib")):
            p = os.path.join(src, "lib", f)
            if f.endswith(".so") or ".so." in f:
                shutil.copy2(p, os.path.join(r, "lib", f), follow_symlinks=False)
        for f in os.listdir(os.path.join(src, "usr/lib")):
            if f.startswith(("libmbed", "libuclient", "libz.")):      # libz: the report's own INDEX.txt (omng_report.h)
                shutil.copy2(os.path.join(src, "usr/lib", f), os.path.join(r, "usr/lib", f), follow_symlinks=False)
        os.makedirs(os.path.join(r, "bin"), exist_ok=True)
        shutil.copy2(os.path.join(src, "bin/uclient-fetch"), os.path.join(r, "bin/uclient-fetch"))
        # --libs DIR: a libustream-ssl.so / libuclient.so pair built elsewhere replaces the image's (a before/after proof of the
        # libraries' patches, or a run before the image is rebuilt with them)
        for f, sub in (("libustream-ssl.so", "lib"), ("libuclient.so", "usr/lib")):
            if self.args.libs and os.path.isfile(os.path.join(self.args.libs, f)):
                shutil.copy2(os.path.join(self.args.libs, f), os.path.join(r, sub, f))
        shutil.copy(os.path.join(pki, "testca.pem"), os.path.join(r, "usr/share/omci-ng/gh_issue_ca.pem"))
        open(os.path.join(r, "etc/peterpon_release"), "w").write(
            'PETERPON_NAME="Peter-Pon"\nPETERPON_REVISION="r999"\nPETERPON_BUILD_DATE="2026-11-15"\n'
            'PETERPON_REPO_URL="https://github.com/%s"\nPETERPON_GH_CLIENT_ID="%s"\n' % (REPO, CLIENT_ID))
        open(os.path.join(r, "tmp/sysinfo/model"), "w").write("Huawei MA5671A\n")
        self.hosts(True)
        open(os.path.join(r, "etc/resolv.conf"), "w").write("nameserver 127.0.0.1\noptions timeout:1 attempts:1\n")

    def hosts(self, on):
        open(os.path.join(self.root, "etc/hosts"), "w").write(
            "127.0.0.1 localhost\n" + ("127.0.0.1 github.com api.github.com\n" if on else ""))

    def run(self, *argv, stdin=None, timeout=90, prog=None, pre=()):
        # QEMU_LD_PREFIX / QEMU_CPU: a child the program starts (--detach) runs through binfmt's qemu, which reads them
        # pre: a command the program runs under (early(): taskset + chrt)
        cmd = list(pre) + ["qemu-mips-static", "-cpu", "34Kf", "-L", self.root] + qemu_target.args(self.root) + \
              ["-E", "OMNG_GH_ROOT=" + self.root, "-E", "QEMU_LD_PREFIX=" + self.root, "-E", "QEMU_CPU=34Kf",
               prog or self.prog] + list(argv)
        p = subprocess.run(cmd, input=stdin, capture_output=True, text=True, timeout=timeout)
        OUTPUTS.append(p.stdout + p.stderr)
        try:
            j = json.loads(p.stdout)
        except ValueError:
            j = None
        return p.returncode, j, p.stdout, p.stderr

    def fetch(self, *argv, timeout=120):
        """the image's own /bin/uclient-fetch (libuclient + libustream-ssl) under qemu: rc, stderr"""
        cmd = ["qemu-mips-static", "-cpu", "34Kf", "-L", self.root] + qemu_target.args(self.root) + \
              [os.path.join(self.root, "bin/uclient-fetch"), "-q", "-O", "/dev/null", "-T", "20"] + list(argv)
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
        return p.returncode, p.stderr

    def path(self, rel):
        return os.path.join(self.root, rel.lstrip("/"))


EARLY_RUNS = 3


def early(srv):
    """TASKS #796 (W1348): the certificate's verdict made to land INSIDE uclient_connect, every time — no hook in the program.
    libustream-ssl takes the first handshake steps inside uclient_connect (init_fd -> ustream_ssl_check_conn); when the fake
    server has answered the ClientHello before the client's first read, the certificate is verified and refused there, and
    libuclient sets the connection's error_code at once but defers its error callback. Arranged by the scheduler alone: the
    fake server's thread and the program on ONE CPU, the program SCHED_IDLE — every wake-up of the server (the connect, the
    ClientHello) preempts the program at once (a SCHED_IDLE task is always preempted by a normal one), so the server's whole
    answer is in the socket before the program reads. Returns the prefix for Box.run and the affinity to restore."""
    cpu = sorted(os.sched_getaffinity(0))[-1]
    tid = srv.t.native_id                      # the serve_forever thread: it accepts and handshakes (do_handshake_on_connect)
    old = os.sched_getaffinity(tid)
    os.sched_setaffinity(tid, {cpu})
    return ["taskset", "-c", str(cpu), "chrt", "--idle", "0"], (tid, old)


def route(on):
    subprocess.run(["ip", "route", "del", "default"], capture_output=True)
    if on:
        sh("ip", "route", "add", "default", "via", "10.9.9.2")


def netns_setup():
    sh("ip", "link", "set", "lo", "up")
    sh("ip", "link", "add", "d0", "type", "dummy")
    sh("ip", "addr", "add", "10.9.9.1/24", "dev", "d0")
    sh("ip", "link", "set", "d0", "up")
    route(True)


# the logger's INDEX.txt as pon_watch writes it (index_build): its own header lines, then the archive's personal-data line —
# omng_report.h's spelling, read from the header itself (one spelling); every value synthetic
def _report_h():
    import re
    h = open(os.path.join(HERE, "..", "..", "common", "omng_report.h")).read()
    return {k: re.search(r'#define %s "([^"]*)"' % k, h).group(1)
            for k in ("OMNG_REPORT_PD_KEY", "OMNG_REPORT_PD_MASKED", "OMNG_REPORT_PD_INCLUDED")}


RH = _report_h()
MASKED, INCLUDED = RH["OMNG_REPORT_PD_MASKED"], RH["OMNG_REPORT_PD_INCLUDED"]


def index_text(personal=MASKED, pd_line=None):
    """pd_line: the whole personal-data line instead of the logger's (None: KEY="personal")"""
    line = pd_line if pd_line is not None else '%s"%s"' % (RH["OMNG_REPORT_PD_KEY"], personal)
    return ("# pon_report INDEX — what this archive holds, written by pon_watch when it packed it. Read README.md first.\n"
            "packed_utc=2026-11-27T10:00:00Z packed_uptime_s=120.0 by=daemon pon_watch=2.0-72\n"
            "serial_vendor=ZQTC\nrelease: PETERPON_REVISION=r999 kernel=6.18.0\n" + line + "\n"
            "archive_never_included=\"the GPON serial past its maker code\"\n"
            "## runs\nrun-syslog.txt  the syslog\n").encode()


def report_tgz(size_pad=0, personal=MASKED, members=None, index=None):
    """the logger's archive: README.md, INDEX.txt (index_text(personal), or `index` bytes), a pad member — or `members`, a list
    of (name, bytes) in order"""
    if members is None:
        members = [("README.md", b"# guide\n"), ("INDEX.txt", index if index is not None else index_text(personal)),
                   ("pad.bin", os.urandom(size_pad) if size_pad else b"x")]
    b = io.BytesIO()
    with tarfile.open(fileobj=b, mode="w:gz", format=tarfile.USTAR_FORMAT) as t:
        for name, data in members:
            ti = tarfile.TarInfo(name)
            ti.size = len(data)
            t.addfile(ti, io.BytesIO(data))
    return b.getvalue()


def logger(box, personal=0, data=None, pack_file="/tmp/pon_report.tgz", pack_seq=3, pid=None):
    open(box.path("/var/run/pon_watch.json"), "w").write(json.dumps(
        {"pid": pid or os.getpid(), "pack_seq": pack_seq, "personal": personal, "pack_file": pack_file, "pack_up": 100}))
    if data is not None:
        open(box.path(pack_file), "wb").write(data)


class OpenSwap:
    """when the program OPENS the file at `path` (inotify IN_OPEN on that inode), `with_data` is renamed over the path at once: the
    descriptor the program holds keeps the first file; a reader that opens the path again later gets the other one"""
    IN_OPEN = 0x20

    def __init__(self, path, with_data):
        import ctypes
        import threading
        self.path, self.done = path, False
        self.tmp = path + ".swap"
        open(self.tmp, "wb").write(with_data)
        libc = ctypes.CDLL(None, use_errno=True)
        self.fd = libc.inotify_init1(os.O_CLOEXEC | os.O_NONBLOCK)
        if self.fd < 0 or libc.inotify_add_watch(self.fd, path.encode(), self.IN_OPEN) < 0:
            raise OSError("inotify")
        self.stop = False
        self.t = threading.Thread(target=self._run, daemon=True)
        self.t.start()

    def _run(self):
        import select
        while not self.stop:
            r, _, _ = select.select([self.fd], [], [], 0.05)
            if r:
                try:
                    os.read(self.fd, 4096)
                except BlockingIOError:
                    continue
                os.rename(self.tmp, self.path)
                self.done = True
                return

    def close(self):
        self.stop = True
        self.t.join()
        os.close(self.fd)


def forget_last(box):
    """the retry guard's record: removed so the next submit posts (each check posts the same words)"""
    p = box.path("/var/run/omci_github.last")
    if os.path.exists(p):
        os.unlink(p)


def inp(**kw):
    d = {"kind": "bug", "comment": "No internet after the OLT restarted.\nIt stays in O5 but no DHCP.",
         "details": {"country": "Portugal", "isp": "SomeISP", "ont": "Huawei HG8245H", "olt_maker": "Huawei"},
         "consent": True, "no_pack": True}
    d.update(kw)
    return json.dumps(d)


# ------------------------------------------------------------------------------------------- the checks
def checks(box, pki, state, only=None):
    srv = {"s": None}

    def serve(cert="good", silent=False):
        if srv["s"]:
            srv["s"].stop()
        srv["s"] = fg.Server(state, silent=True) if silent else fg.Server(state, f"{pki}/{cert}.pem", f"{pki}/{cert}.key")

    def want(name):
        return not only or only == name

    state.reset()
    serve("good")
    tok_path = box.path("/etc/omci_github.token")
    pend_path = box.path("/var/run/omci_github.login")

    if want("status"):
        rc, j, _, _ = box.run("status")
        check("status", rc == 0 and j and j["logged_in"] is False and j["configured"] is True and j["repo"] == REPO and
              j["revoke_url"].endswith(CLIENT_ID), repr(j))

    if want("reach_route"):
        route(False)
        rc, j, _, _ = box.run("reachable", "--timeout", "3")
        route(True)
        check("reach_route", rc == 0 and j and j["reachable"] is False and j["stage"] == "route", repr(j))

    if want("reach_dns"):
        box.hosts(False)
        rc, j, _, _ = box.run("reachable", "--timeout", "5")
        box.hosts(True)
        check("reach_dns", rc == 0 and j and j["reachable"] is False and j["stage"] == "dns", repr(j))

    if want("reach_ok"):
        state.reset()
        rc, j, _, _ = box.run("reachable", "--timeout", "10")
        check("reach_ok", rc == 0 and j and j["reachable"] is True and state.requests and state.requests[0]["path"] == "/",
              repr(j))

    for cert, stage in (("untrusted", "cert"), ("otherhost", "cert"), ("expired", "clock")):
        name = "reach_" + cert
        if want(name):
            serve(cert)
            state.reset()
            rc, j, _, _ = box.run("reachable", "--timeout", "10")
            check(name, rc == 0 and j and j["reachable"] is False and j["stage"] == stage and not state.requests,
                  "%r, requests seen: %d" % (j, len(state.requests)))
            serve("good")
        # TASKS #796: the same refusal with its verdict inside uclient_connect (early()): the stage still from the connection's
        # own error, never "could not be finished". EARLY_RUNS runs, EVERY one must pass: the arrangement puts the verdict there
        # on nearly every run, not on all (a SCHED_IDLE task still gets a sliver of CPU) — measured W1348 (load 41-46, 20 runs
        # of the three refusals): without the connection's own read 175 of 180 such runs answered "http" (and 25 of 60 plain
        # ones); with it 0 of 180 and 0 of 60
        if want(name) or want(name + "_early"):
            serve(cert)
            bad = []
            for _ in range(EARLY_RUNS):
                state.reset()
                pre, (tid, old) = early(srv["s"])
                try:
                    rc, j, _, _ = box.run("reachable", "--timeout", "10", pre=pre)
                finally:
                    os.sched_setaffinity(tid, old)
                if not (rc == 0 and j and j["reachable"] is False and j["stage"] == stage and not state.requests):
                    bad.append("%r, requests seen: %d" % (j, len(state.requests)))
            check(name + "_early", not bad, "%d of %d runs: %s" % (len(bad), EARLY_RUNS, bad[:1]))
            serve("good")

    if want("reach_silent"):
        serve(silent=True)
        t0 = time.time()
        rc, j, _, _ = box.run("reachable", "--timeout", "2")
        check("reach_silent", rc == 0 and j and j["reachable"] is False and j["stage"] == "timeout" and time.time() - t0 < 15,
              repr(j))
        serve("good")

    # ---- the device flow
    if want("login_baduri"):
        state.reset()
        state.verification_uri = "https://evil.example/login/device"
        rc, j, _, _ = box.run("login", "start")
        check("login_baduri", rc == 6 and j and j["code"] == "login-failed" and not os.path.exists(pend_path), repr(j))
        state.verification_uri = "https://github.com/login/device"

    if want("login") or want("submit") or want("token"):
        state.reset()
        rc, j, _, _ = box.run("login", "start")
        check("login_start", rc == 0 and j and j["code"] == "login-pending" and j["user_code"] == "WDJB-MJHT" and
              j["verification_uri"] == "https://github.com/login/device" and j["interval_s"] == 1, repr(j))
        check("login_pending_0600", os.path.exists(pend_path) and (os.stat(pend_path).st_mode & 0o777) == 0o600)
        n0 = len(state.requests)
        rc, j, _, _ = box.run("login", "poll")
        check("login_interval_honoured", rc == 0 and j and j["code"] == "login-pending" and j["wait_s"] >= 1 and
              len(state.requests) == n0, "%r, %d new requests" % (j, len(state.requests) - n0))
        state.token_answers = ["pending", "slow_down:3", "ok"]
        time.sleep(1.2)
        rc, j, _, _ = box.run("login", "poll")
        check("login_poll_pending", rc == 0 and j and j["code"] == "login-pending" and j["interval_s"] == 1, repr(j))
        time.sleep(1.2)
        rc, j, _, _ = box.run("login", "poll")
        check("login_slow_down", rc == 0 and j and j["code"] == "login-pending" and j["interval_s"] == 3 and j["wait_s"] >= 2,
              repr(j))
        time.sleep(3.2)
        rc, j, _, _ = box.run("login", "poll")
        check("login_ok", rc == 0 and j and j["code"] == "logged-in" and j["account"] == "octo-owner", repr(j))
        check("token_0600", os.path.exists(tok_path) and (os.stat(tok_path).st_mode & 0o777) == 0o600)
        check("token_stored", os.path.exists(tok_path) and open(tok_path).read().split("\n")[0] == fg.TOKEN)
        check("pending_gone", not os.path.exists(pend_path))
        web = [r for r in state.requests if r["host"] == "github.com"]
        check("device_flow_no_auth", web and all("Authorization" not in r["headers"] for r in web))
        rc, j, out, _ = box.run("status")
        check("status_logged_in", rc == 0 and j and j["logged_in"] is True and j["account"] == "octo-owner" and
              fg.TOKEN not in out, repr(j))

    if want("login_denied") or want("login_expired"):
        for ans, code in (("denied", "login-denied"), ("expired", "login-expired")):
            state.reset()
            box.run("login", "start")
            state.token_answers = [ans]
            time.sleep(1.2)
            rc, j, _, _ = box.run("login", "poll")
            check("login_" + ans, rc == 6 and j and j["code"] == code and not os.path.exists(pend_path), repr(j))

    # ---- submit
    if want("submit") or want("token"):
        rc, j, _, _ = box.run("submit", "--input", "-", stdin=inp(consent=False))
        check("submit_no_consent", rc == 3 and j and j["code"] == "consent-missing", repr(j))
        rc, j, _, _ = box.run("submit", "--input", "-", stdin='{"kind":"bug","comment":"   "}')
        check("submit_bad_input", rc == 2 and j and j["code"] == "bad-input", repr(j))

        # a logger RECORDING with consent: refused before it is asked to pack — even when the file there says "masked" (the next
        # pack would include personal data; the judge of what is sent is report_judge's)
        logger(box, personal=1, data=report_tgz())
        state.reset()
        rc, j, _, _ = box.run("submit", "--input", "-", stdin=inp())
        g = state.gists.get("aa11bb22cc33dd44ee55ff6600778899", {})
        check("submit_consent_report_never_sent", rc == 0 and j and j["report"] is None and "personal" in (j.get("report_note") or "")
              and not any(k.startswith("pon_report") for k in g.get("files", {})), repr(j))

        data = report_tgz()
        logger(box, personal=0, data=data)
        forget_last(box)
        state.reset()
        rc, j, _, _ = box.run("submit", "--input", "-", stdin=inp())
        g = state.gists.get("aa11bb22cc33dd44ee55ff6600778899", {})
        files = g.get("files", {})
        ok = rc == 0 and j and j["code"] == "posted" and j["issue"]["number"] == 42 and \
            j["issue"]["url"] == "https://github.com/%s/issues/42" % REPO and \
            j["gist"]["url"] == "https://gist.github.com/octo-owner/aa11bb22cc33dd44ee55ff6600778899"
        check("submit_posted", ok, repr(j))
        check("gist_secret", g.get("public") is False, repr(g.get("public")))
        check("gist_files", set(files) == {"README.md", "details.json", "INDEX.txt", "pon_report.tgz.b64"}, repr(sorted(files)))
        rep = base64.b64decode(files.get("pon_report.tgz.b64", {}).get("content", "")) if files else b""
        det = json.loads(files["details.json"]["content"]) if "details.json" in files else {}
        check("gist_report_bytes", rep == data and det.get("report", {}).get("sha256") == hashlib.sha256(data).hexdigest(),
              "%d vs %d bytes" % (len(rep), len(data)))
        check("gist_details", det.get("details") == {"country": "Portugal", "isp": "SomeISP", "ont": "Huawei HG8245H",
                                                       "olt_maker": "Huawei"}, repr(det.get("details")))
        check("gist_index", files.get("INDEX.txt", {}).get("content", "") == index_text().decode(),
              repr(files.get("INDEX.txt", {}).get("content", ""))[:200])
        iss = [r for r in state.requests if r["path"] == "/repos/%s/issues" % REPO]
        ib = json.loads(iss[0]["body"]) if iss else {}
        body = ib.get("body", "")
        check("issue_links_gist", "https://gist.github.com/octo-owner/aa11bb22cc33dd44ee55ff6600778899" in body and
              ib.get("title", "").startswith("[Bug] No internet after the OLT restarted.") and "r999" in ib.get("title", ""),
              repr(ib.get("title")))
        check("issue_low_profile", not any(v in body for v in ("Portugal", "SomeISP", "HG8245H")) and
              "Firmware:** Peter-Pon r999" in body and "Huawei MA5671A" in body, body)
        api = [r for r in state.requests if r["host"] == "api.github.com"]
        check("token_only_in_auth", all(fg.TOKEN not in r["body"].decode(errors="replace") and fg.TOKEN not in r["path"]
                                        for r in state.requests) and
              all(r["headers"].get("Authorization") == "Bearer " + fg.TOKEN for r in api))
        posts = [r for r in state.requests if r["method"] == "POST"]
        check("posts_content_length", posts and all("Transfer-Encoding" not in r["headers"] and
                                                    r["headers"].get("Content-Length") == str(len(r["body"])) for r in posts),
              repr([(r["path"], r["headers"].get("Content-Length"), r["headers"].get("Transfer-Encoding")) for r in posts]))

        state.reset()
        rc, j, _, _ = box.run("submit", "--input", "-", stdin=inp())
        check("submit_retry_guard", rc == 0 and j and j["code"] == "already-posted" and j["issue"]["number"] == 42 and
              not state.requests, "%r, %d requests" % (j, len(state.requests)))
        forget_last(box)

        big = report_tgz(size_pad=1500 * 1000)
        logger(box, personal=0, data=big)
        state.reset()
        forget_last(box)
        rc, j, _, _ = box.run("submit", "--input", "-", stdin=inp(), timeout=300)
        files = state.gists.get("aa11bb22cc33dd44ee55ff6600778899", {}).get("files", {})
        parts = sorted(k for k in files if k.startswith("pon_report.tgz.b64."))
        joined = base64.b64decode("".join(files[k]["content"] for k in parts)) if parts else b""
        check("submit_parts", rc == 0 and j and j["report"]["parts"] == 3 and len(parts) == 3 and joined == big,
              "%r parts=%r" % (j and j.get("report"), parts))

        state.reset()
        rc, j, _, _ = box.run("submit", "--input", "-", stdin=inp(kind="suggestion", details={}, report=False,
                                                                     comment="Please add a dark theme"))
        check("suggestion_no_gist", rc == 0 and j and j["gist"] is None and not state.gists and
              any(r["path"].endswith("/issues") for r in state.requests), repr(j))

        logger(box, personal=0, data=report_tgz())
        state.reset()
        state.issue_status = 403
        forget_last(box)
        rc, j, _, _ = box.run("submit", "--input", "-", stdin=inp())
        check("issue_refused_gist_deleted", rc == 6 and j and j["code"] == "issue-refused" and
              state.deleted == ["aa11bb22cc33dd44ee55ff6600778899"], "%r deleted=%r" % (j, state.deleted))

        state.reset()
        rc, j, out, _ = box.run("submit", "--input", "-", "--dry-run", stdin=inp())
        check("submit_dry_run", rc == 0 and j and j["code"] == "dry-run" and j["gist"]["public"] is False and
              not state.requests and fg.TOKEN not in out, "%r, %d requests" % (j and j.get("code"), len(state.requests)))
        fb = (j or {}).get("fallback") or {}
        check("dry_run_fallback", (fb.get("new_issue_url") or "").startswith("https://github.com/%s/issues/new?title=" % REPO) and
              "how" in fb and not any(v in fb["new_issue_url"] for v in ("Portugal", "SomeISP", "HG8245H")), repr(fb)[:300])

    if want("report_judge"):
        # r684 part RV1 (review C F1): what goes to GitHub is judged by the ARCHIVE'S OWN BYTES (omng_report.h) — its INDEX.txt
        # read from the descriptor that is hashed and sent — never by the running logger's flag; asked for a new report, only one
        # the logger finished after the asking goes
        import threading
        open(tok_path, "w").write(fg.TOKEN + "\nocto-owner\ngist,public_repo\n")
        os.chmod(tok_path, 0o600)
        gid = "aa11bb22cc33dd44ee55ff6600778899"
        pk = box.path("/tmp/pon_report.tgz")

        def post(**kw):
            forget_last(box)
            state.reset()
            rc, j, _, _ = box.run("submit", "--input", "-", stdin=inp(**kw), timeout=180)
            files = state.gists.get(gid, {}).get("files", {})
            parts = sorted(k for k in files if k.startswith("pon_report"))
            rep = b"".join(base64.b64decode(files[k]["content"]) for k in parts)
            return rc, j or {}, rep, files.get("INDEX.txt", {}).get("content")

        def dry():
            state.reset()
            rc, j, _, _ = box.run("submit", "--input", "-", "--dry-run", stdin=inp())
            return rc, j or {}

        def note(j):
            return j.get("report_note") or ""

        # (a) pon_watch.json says no consent, the file at pack_file is a WITH-consent archive (what a consent logger writes as it
        # stops): nothing of it goes; the issue still goes, with the note
        logger(box, personal=0, data=report_tgz(personal=INCLUDED))
        rc, j, rep, idx = post()
        check("judge_consent_archive_not_sent", rc == 0 and j.get("code") == "posted" and j.get("report") is None and
              "includes personal data" in note(j) and not rep and idx is None, repr(j)[:300])
        # (b) asked for a new report (no_pack false) and none came in the wait: nothing goes — neither an old consent archive nor an
        # old no-consent one (it may predate the owner's consent change)
        for tag, data in (("consent", report_tgz(personal=INCLUDED)), ("masked", report_tgz())):
            logger(box, personal=0, data=data)
            rc, j, rep, idx = post(no_pack=False, wait_s=1)
            check("judge_wait_ran_out_" + tag, rc == 0 and j.get("code") == "posted" and j.get("report") is None and
                  "not finished a new report" in note(j) and not rep and idx is None, repr(j)[:300])
        # ... and one the logger finishes within the wait (pack_seq moves, the file replaced as pon_watch does: rename) goes, fresh
        new = report_tgz()
        logger(box, personal=0, data=report_tgz(personal=INCLUDED))

        def pack_later():
            time.sleep(1.5)
            open(pk + ".n", "wb").write(new)
            os.rename(pk + ".n", pk)
            logger(box, personal=0, pack_seq=4)
        th = threading.Thread(target=pack_later)
        th.start()
        rc, j, rep, idx = post(no_pack=False, wait_s=10)
        th.join()
        r = j.get("report") or {}
        fresh_ok = rc == 0 and r.get("fresh") is True and rep == new
        # ... but a RESTARTED logger (another pid; its pack_seq counts from 0 again) has not packed for this asking: nothing goes
        logger(box, personal=0, data=report_tgz(personal=INCLUDED))

        def restart_later():
            time.sleep(1.5)
            open(pk + ".n", "wb").write(report_tgz())
            os.rename(pk + ".n", pk)
            logger(box, personal=0, pack_seq=0, pid=1)
        th = threading.Thread(target=restart_later)
        th.start()
        rc2, j2, rep2, _ = post(no_pack=False, wait_s=4)
        th.join()
        check("judge_restarted_logger_not_fresh", rc2 == 0 and j2.get("report") is None and "not finished a new report" in note(j2)
              and not rep2, repr(j2)[:300])
        check("judge_fresh_sent", fresh_ok and idx == index_text().decode() and
              r.get("personal") is False and r.get("personal_data") == MASKED, repr(j)[:300])
        # (c) the preview takes the file there is, judged the same way, and says what the archive says
        logger(box, personal=0, data=report_tgz(personal=INCLUDED))
        rc, j = dry()
        gf = (j.get("gist") or {}).get("files") or []
        check("judge_dry_run_consent", rc == 0 and j.get("code") == "dry-run" and j.get("report") is None and
              "includes personal data" in note(j) and not any(f.startswith(("pon_report", "INDEX")) for f in gf), repr(j)[:300])
        logger(box, personal=0, data=report_tgz())
        rc, j = dry()
        r = j.get("report") or {}
        check("judge_dry_run_says", rc == 0 and r.get("personal") is False and r.get("personal_data") == MASKED and
              r.get("fresh") is False, repr(r))
        # (d) an archive that does not SAY no consent, however: not the logger's layout, no line, a garbled value, the first line
        # of that name says included, not gzip, cut short
        key = RH["OMNG_REPORT_PD_KEY"]
        bad = [
            ("no_index", report_tgz(members=[("README.md", b"# guide\n"), ("pad.bin", b"x")]), "cannot be read"),
            ("index_third", report_tgz(members=[("README.md", b"g\n"), ("other.txt", b"o\n"), ("INDEX.txt", index_text())]),
             "cannot be read"),
            ("index_after_other", report_tgz(members=[("other.txt", b"o\n"), ("INDEX.txt", index_text())]), "cannot be read"),
            ("no_line", report_tgz(index=b"# pon_report INDEX\nrun-syslog.txt  the syslog\n"), "does not say"),
            ("unquoted", report_tgz(index=index_text(pd_line=key + MASKED)), "does not say"),
            ("trailing", report_tgz(index=index_text(pd_line='%s"%s" ok' % (key, MASKED))), "does not say"),
            ("cr", report_tgz(index=index_text(pd_line='%s"%s"\r' % (key, MASKED))), "does not say"),
            ("short_value", report_tgz(index=index_text(pd_line='%s"personal data: masked"' % key)), "does not say"),
            ("first_line_wins", report_tgz(index=index_text(personal=INCLUDED) + ('%s"%s"\n' % (key, MASKED)).encode()),
             "includes personal data"),
            ("not_gzip", b"this is not a gzip'd tar\n" * 40, "cannot be read"),
            ("cut_short", report_tgz()[:40], "cannot be read"),
            # the line read only in INDEX.txt's first 16 KiB (OMNG_REPORT_JUDGED, both programs): one further down is not read
            ("line_past_span", report_tgz(index=b"# filler line\n" * 1200 + ('%s"%s"\n' % (key, MASKED)).encode()), "does not say"),
        ]
        for tag, data, why in bad:
            logger(box, personal=0, data=data)
            rc, j = dry()
            check("judge_refuses_" + tag, rc == 0 and j.get("code") == "dry-run" and j.get("report") is None and why in note(j),
                  repr(j.get("report")) + " " + note(j))
        # an INDEX.txt longer than gh_issue's 256-KiB buffer (a long run list) that says "masked": the report goes, the gist
        # without the cut INDEX.txt
        data = report_tgz(index=index_text() + b"run-0000.txt  123 bytes\n" * 12000)
        logger(box, personal=0, data=data)
        rc, j, rep, idx = post()
        check("judge_long_index_sent", rc == 0 and (j.get("report") or {}).get("personal") is False and rep == data and idx is None,
              repr(j)[:300])
        # (e) the file SWAPPED after the program opened it (a no-consent archive renamed over a consent one): the bytes it holds,
        # hashes and would send are the consent archive's — refused; a judge that opened the path again would see the other file.
        # The consent archive is ~3 MB so its digest takes long enough for the swap (inotify, at the open) to land before it ends
        logger(box, personal=0, data=report_tgz(size_pad=3 * 1000 * 1000, personal=INCLUDED))
        sw = OpenSwap(pk, report_tgz())
        rc, j, rep, idx = post()
        sw.close()
        check("judge_swap_after_open", sw.done and rc == 0 and j.get("report") is None and "includes personal data" in note(j) and
              not rep, "swapped=%r %r" % (sw.done, repr(j)[:300]))
        forget_last(box)

    if want("slow_reader"):
        # W1278 §3 / W1281: a multi-MB gist to a server that reads slowly (8 KiB per 50 ms, a small window): the upload runs into a
        # full socket many times and must resume each time — fd-mode TLS has no write event of its own
        open(tok_path, "w").write(fg.TOKEN + "\nocto-owner\ngist,public_repo\n")
        os.chmod(tok_path, 0o600)
        big = report_tgz(size_pad=1500 * 1000)
        logger(box, personal=0, data=big)
        forget_last(box)
        state.reset()
        state.read_chunk = 8192
        serve("good")
        # the client's send buffer capped too (this namespace's own sysctl): without it the loopback's autotuned buffer takes
        # the whole body and no write ever finds the socket full (measured W1281: the check then proves nothing)
        wmem = open("/proc/sys/net/ipv4/tcp_wmem").read()
        open("/proc/sys/net/ipv4/tcp_wmem", "w").write("4096 16384 65536\n")
        t0 = time.time()
        rc, j, _, err = box.run("submit", "--input", "-", stdin=inp(), timeout=300)
        files = state.gists.get("aa11bb22cc33dd44ee55ff6600778899", {}).get("files", {})
        parts = sorted(k for k in files if k.startswith("pon_report.tgz.b64."))
        joined = base64.b64decode("".join(files[k]["content"] for k in parts)) if parts else b""
        check("submit_slow_reader", rc == 0 and j and j.get("code") == "posted" and joined == big,
              "rc %d %r after %.0f s: %s" % (rc, j and (j.get("code"), j.get("stage")), time.time() - t0, err.strip()[:200]))
        open("/proc/sys/net/ipv4/tcp_wmem", "w").write(wmem)
        state.reset()
        serve("good")
        forget_last(box)

    # ---- the image's HTTPS libraries themselves (libustream-ssl + libuclient patches, W1281), through /bin/uclient-fetch (its
    # exit 8 = an HTTP answer other than 200: the fake answers a gist 201)
    ca = "--ca-certificate=" + os.path.join(pki, "testca.pem")
    auth = "--header=Authorization: Bearer " + fg.TOKEN
    gist = json.dumps({"public": False, "files": {"a.txt": {"content": "hello"}}})
    if want("fetch_otherhost"):
        # a certificate of the trusted CA issued to ANOTHER host: the queued request (Authorization, body) never reaches it
        serve("otherhost")
        state.reset()
        rc, err = box.fetch(ca, auth, "--post-data=" + gist, "https://api.github.com/gists")
        check("fetch_otherhost", rc != 0 and not state.requests, "rc %d, requests seen: %d" % (rc, len(state.requests)))
        state.reset()
        rc, err = box.fetch(ca, auth, "--post-data=" + gist, "--no-check-certificate", "https://api.github.com/gists")
        check("fetch_otherhost_probe_alive", len(state.requests) == 1, "the control (no certificate check) reached the fake "
              "%d times: the probe does not see a request" % len(state.requests))
        serve("good")

    if want("fetch_content_length"):
        # a caller-set Content-Length: the body goes as is, no chunked framing (the control without it is chunked)
        state.reset()
        rc, err = box.fetch(ca, auth, "--header=Content-Length: %d" % len(gist), "--post-data=" + gist,
                            "https://api.github.com/gists")
        r = state.requests[0] if state.requests else {}
        check("fetch_content_length", rc in (0, 8) and r and "Transfer-Encoding" not in r["headers"] and
              r["headers"].get("Content-Length") == str(len(gist)) and r["body"] == gist.encode(),
              "rc %d %r" % (rc, r and r["headers"]))
        state.reset()
        rc, err = box.fetch(ca, auth, "--post-data=" + gist, "https://api.github.com/gists")
        r = state.requests[0] if state.requests else {}
        check("fetch_chunked_default", rc in (0, 8) and r and "chunked" in r["headers"].get("Transfer-Encoding", "") and
              r["body"] == gist.encode(), "rc %d %r" % (rc, r and r["headers"]))

    if want("fetch_slow_upload"):
        # 2 MB to a slow reader with a small window and a capped send buffer: the upload must resume after every full socket
        body = json.dumps({"public": False, "files": {"big.txt": {"content": base64.b64encode(os.urandom(1500 * 1000)).decode()}}})
        bf = os.path.join(box.work, "big.json")
        open(bf, "w").write(body)
        state.reset()
        state.read_chunk = 8192
        serve("good")
        wmem = open("/proc/sys/net/ipv4/tcp_wmem").read()
        open("/proc/sys/net/ipv4/tcp_wmem", "w").write("4096 16384 65536\n")
        t0 = time.time()
        rc, err = box.fetch(ca, auth, "--header=Content-Length: %d" % len(body), "--post-file=" + bf, "-T", "90",
                            "https://api.github.com/gists", timeout=200)
        open("/proc/sys/net/ipv4/tcp_wmem", "w").write(wmem)
        r = state.requests[0] if state.requests else {}
        check("fetch_slow_upload", rc in (0, 8) and r and r["body"] == body.encode(),
              "rc %d after %.0f s, %d of %d bytes: %s" % (rc, time.time() - t0, len(r.get("body", b"")) if r else 0, len(body),
                                                         err.strip()[:200]))
        state.reset()
        serve("good")

    if want("consent"):
        # W1446 RP: the sentence true for the kind — model_works: one public issue and NO gist; model_data: the gist with the
        # scrubbed session / the sealed block; an unknown kind refused
        rc1, j1, _, _ = box.run("consent", "--kind", "model_works")
        rc2, j2, _, _ = box.run("consent", "--kind", "model_data")
        rc3, j3, _, _ = box.run("consent", "--kind", "bug")
        rc4, j4, _, _ = box.run("consent", "--kind", "nope")
        check("consent_per_kind", rc1 == 0 and "ONE public issue" in j1["text"] and "no gist" in j1["text"] and
              rc2 == 0 and "secret gist" in j2["text"] and "sealed block" in j2["text"] and "without personal data" in j2["text"] and
              rc3 == 0 and "secret gist" in j3["text"] and j3["kind"] == "bug" and rc4 == 2 and j4["code"] == "usage",
              "%r %r %r %r" % (j1, j2, j3, j4))
        rc, j, _, _ = box.run("consent")
        check("consent", rc == 0 and j and j["code"] == "consent" and "public issue" in j["text"] and "secret gist" in j["text"],
              repr(j))

    if want("job"):
        # TASKS #777 R2: the send is gh_issue's job — --detach answers at once, the answer lands in status.job; one at a time
        open(tok_path, "w").write(fg.TOKEN + "\nocto-owner\ngist,public_repo\n")
        os.chmod(tok_path, 0o600)
        jin = os.path.join(box.root, "tmp/job_in.json")

        def job_wait(secs):
            j = None
            for _ in range(int(secs * 4)):
                _, j, _, _ = box.run("status")
                if j and not j["job"]["running"] and j["job"]["result"]:
                    break
                time.sleep(0.25)
            return (j or {}).get("job") or {}

        logger(box, personal=0, data=report_tgz())
        forget_last(box)
        state.reset()
        open(jin, "w").write(inp(consent=False))
        rc, j, _, _ = box.run("submit", "--detach", "--input", jin)
        _, st, _, _ = box.run("status")
        check("job_detach_refusal", rc == 3 and j and j["code"] == "consent-missing" and not state.requests and
              (st or {}).get("job", {}).get("running") is False, "%r %r" % (j, st and st.get("job")))
        open(jin, "w").write(inp(comment="A detached send"))
        rc, j, _, _ = box.run("submit", "--detach", "--input", jin)
        jb = job_wait(60)
        check("job_detach", rc == 0 and j and j["code"] == "started" and j["started"] is True and j["action"] == "submit" and
              jb.get("action") == "submit" and (jb.get("result") or {}).get("code") == "posted" and
              not os.path.exists(box.path("/var/run/omci_github.job.in")),
              "%r %r" % (j, jb))
        # busy: a slow send runs (detached); a foreground submit meanwhile answers busy and posts nothing
        big = report_tgz(size_pad=1500 * 1000)
        logger(box, personal=0, data=big)
        forget_last(box)
        state.reset()
        state.read_chunk = 8192
        serve("good")
        wmem = open("/proc/sys/net/ipv4/tcp_wmem").read()
        open("/proc/sys/net/ipv4/tcp_wmem", "w").write("4096 16384 65536\n")
        open(jin, "w").write(inp(comment="A slow send"))
        rc, j, _, _ = box.run("submit", "--detach", "--input", jin)
        time.sleep(2)
        _, st, _, _ = box.run("status")
        running = (st or {}).get("job", {}).get("running")
        rc2, j2, _, _ = box.run("submit", "--input", "-", stdin=inp(comment="A second send"))
        rc3, j3, _, _ = box.run("fallback", "--input", "-", stdin=inp(comment="A second send"))
        jb = job_wait(120)
        open("/proc/sys/net/ipv4/tcp_wmem", "w").write(wmem)
        iss = [r for r in state.requests if r["path"].endswith("/issues")]
        check("job_busy", running is True and rc2 == 6 and j2 and j2["code"] == "busy" and rc3 == 6 and j3 and
              j3["code"] == "busy" and (jb.get("result") or {}).get("code") == "posted" and len(iss) == 1,
              "running=%r second=%r/%r fallback=%r result=%r issues=%d" % (running, rc2, j2, j3, jb.get("result"), len(iss)))
        state.reset()
        serve("good")
        # a job whose holder vanished (killed, power cut) reads "stopped", never "running" forever
        open(box.path("/var/run/omci_github.job"), "w").write('{"action":"submit","started_ms":1,"result":null}\n')
        _, st, _, _ = box.run("status")
        jb = (st or {}).get("job") or {}
        check("job_stopped", jb.get("running") is False and jb.get("action") == "submit" and
              (jb.get("result") or {}).get("code") == "stopped", repr(jb))
        forget_last(box)

    if want("fallback"):
        logger(box, personal=0, data=report_tgz())
        rc, j, _, _ = box.run("fallback", "--input", "-", stdin=inp(comment="x " * 3900))
        url = (j or {}).get("new_issue_url") or ""
        check("fallback_url", rc == 0 and url.startswith("https://github.com/%s/issues/new?title=" % REPO) and
              len(url) <= 6000 and j["body_cut"] is True and j["report"]["personal"] is False, "%d bytes %r" % (len(url), j and j.get("code")))
        check("fallback_low_profile", not any(v in url for v in ("Portugal", "SomeISP", "HG8245H")) and
              "Country: Portugal" in (j or {}).get("details_text", ""), url[:200])

    if want("submit") or want("token"):
        # GitHub no longer accepting the login: forgotten
        logger(box, personal=0, data=report_tgz())
        state.reset()
        state.gist_status = 401
        forget_last(box)
        rc, j, _, _ = box.run("submit", "--input", "-", stdin=inp())
        check("login_revoked_forgotten", rc == 4 and j and j["code"] == "login-expired" and not os.path.exists(tok_path), repr(j))
        state.gist_status = 201
        rc, j, _, _ = box.run("submit", "--input", "-", stdin=inp())
        check("submit_no_login", rc == 4 and j and j["code"] == "not-logged-in", repr(j))
        open(tok_path, "w").write(fg.TOKEN + "\nocto-owner\ngist,public_repo\n")
        os.chmod(tok_path, 0o600)

    if want("logout"):
        rc, j, _, _ = box.run("logout")
        check("logout", rc == 0 and j and j["code"] == "logged-out" and not os.path.exists(tok_path) and
              j["revoke_url"].endswith(CLIENT_ID), repr(j))


    # ---- W1446 part RP (TASKS #871): the foreign session, the model reports (I4, I5) ----------------------------------------
    if any(want(n) for n in ("foreign", "foreign_bounds", "model_dry", "model_post", "model_fallback")):
        foreign_and_model(box, state, want)

    if want("cli"):
        rc, _, out, _ = box.run("--help")
        check("cli_help", rc == 0 and out.startswith("usage: gh_issue"))
        rc, j, _, err = box.run("frobnicate")
        check("cli_usage", rc == 2 and "frobnicate" in err, err)

    if srv["s"]:
        srv["s"].stop()
    check("token_in_no_output", not any(fg.TOKEN in o for o in OUTPUTS), "a run printed the token")



# ------------------------------------------------------------------------------------------- W1446 part RP
# THE FAKES (host shell, run as gh_issue's children through qemu's execve): pon_watch --scrub-omci prints the REAL scrubbed text of
# foreign_frames.py's session (foreign_scrubbed.txt, the patched logger's output) and keeps the log it was handed; omng
# `profile scan FILE --json` refuses a file holding OWN_CANARY (this unit's value: the real scan is profile_test.py's group
# `foreign`) and
# `agent model_report --json` prints MODEL_DOC (part RU's command, standing in)
OWN_CANARY = "OWNSERIAL0042"
MODEL_DOC = {"model": {"device": "g010g_r", "build": "3FE49717AOCK67"}, "fidelity": {"g": 2, "l": "runs", "s": "firmware"},
             "olt": {"vendor": "ALCL", "version": "x"}, "services_delivered": 3, "hours_in_o5": 51.5, "reregistrations": 1,
             "requests": {"262": {"set": 8}}, "asked_unknown": [{"attr": "263.5", "reads": 2}], "original_is_model": "yes"}
FAKE_PW = """#!/bin/sh
# fake pon_watch --scrub-omci FILE (W1446 RP): mode from %(root)s/fake_pw.mode
m=$(cat '%(root)s/fake_pw.mode' 2>/dev/null)
[ "$1" = --scrub-omci ] || exit 3
cp "$2" '%(root)s/last.omci'
case "$m" in
fail) echo 'pon_watch: BROKEN PROBE' >&2; exit 2 ;;
nomask) echo '# pon_watch --scrub-omci: (no personal-data line)'; echo 'body' ;;
own) cat '%(fix)s'; echo '#99 t=99s up ONU>OLT tci=0x0099 Get response class 257 (ONU2-G) inst 0x0000 %(own)s' ;;
*) cat '%(fix)s' ;;
esac
"""
FAKE_OMNG = """#!/bin/sh
# fake omng (W1446 RP): profile scan FILE --json · agent model_report --json
if [ "$1" = profile ] && [ "$2" = scan ] && [ "$4" = --json ]; then
  echo "$3" >> '%(root)s/scans.log'
  if grep -q '%(own)s' "$3"; then
    echo '{"ok":false,"code":"refused","refused":{"field":"the file","why":"the GPON serial of this unit","advice":"change it"}}'
    exit 4
  fi
  echo '{"ok":true,"code":"clean","refused":null}'; exit 0
fi
if [ "$1" = agent ] && [ "$2" = model_report ]; then cat '%(root)s/model_doc.json'; exit 0; fi
exit 2
"""


def foreign_and_model(box, state, want):
    sys.path.insert(0, HERE)
    import foreign_frames as ff
    root = box.root
    fix = os.path.join(HERE, "foreign_scrubbed.txt")
    os.makedirs(box.path("/usr/sbin"), exist_ok=True)
    for name, text in (("pon_watch", FAKE_PW), ("omng", FAKE_OMNG)):
        f = box.path("/usr/sbin/" + name)
        open(f, "w").write(text % {"root": root, "fix": fix, "own": OWN_CANARY})
        os.chmod(f, 0o755)
    open(box.path("/model_doc.json"), "w").write(json.dumps(MODEL_DOC))
    mode = box.path("/fake_pw.mode")
    open(mode, "w").write("ok")
    fdir = box.path("/tmp/omci-ng-foreign")
    F = ff.frames()

    def put(seq, frames, sid="s1", direction=None):
        return box.run("foreign", "put", "--input", "-", stdin=json.dumps({"id": sid, "seq": seq, "frames": frames, "dir": direction}))

    def none_of(text, extra=()):
        low = text.lower()
        return [c for c in list(ff.CANARIES) + list(extra) if c.lower() in low]

    if want("foreign_bounds") or want("foreign"):
        bad = []
        for name, fr in (("40 B", F[0][:80]), ("a device id 0x0b", F[0][:6] + "0b" + F[0][8:]), ("not hex", "zz" * 44),
                         ("50 B", F[0] + "0000")):
            rc, j, _, _ = put(0, [fr])
            if not (rc == 2 and j and j["code"] == "bad-input"):
                bad.append("%s: %r" % (name, j))
        rc, j, _, _ = put(0, [F[0]] * 257)
        if not (rc == 2 and j and j["code"] == "bad-input"):
            bad.append("257 frames: %r" % j)
        rc, j, _, _ = put(0, [F[0]], direction="up")
        if not (rc == 2 and j and j["code"] == "bad-input"):
            bad.append("dir up: %r" % j)
        rc, j, _, _ = put(1, [F[0]], sid="nosuch")
        if not (rc == 6 and j and j["code"] == "unknown-session"):
            bad.append("no session: %r" % j)
        check("foreign_bounds", not bad, "; ".join(bad))
        # at most 4,096 frames a session: the 17th chunk of 256 is refused and the session goes
        rc, j = 0, None
        for k in range(17):
            rc, j, _, _ = put(k, [F[k % len(F)]] * 256, sid="big")
            if rc:
                break
        check("foreign_cap", k == 16 and rc == 6 and j and j["code"] == "too-large" and not os.path.exists(os.path.join(fdir, "frames")),
              "chunk %d: %r" % (k, j))

    if want("foreign") or want("model_dry") or want("model_post") or want("model_fallback"):
        open(mode, "w").write("ok")
        rc1, j1, _, _ = put(0, F[:5])
        rc2, j2, _, _ = put(2, F[5:])                                  # out of order
        rc3, j3, _, _ = put(1, F[5:])
        rcd, jd, outd, errd = box.run("foreign", "done", "--input", "-", stdin='{"id":"s1"}')
        sess = os.path.join(fdir, "session.txt")
        txt = open(sess).read() if os.path.exists(sess) else ""
        log = open(box.path("/last.omci"), "rb").read() if os.path.exists(box.path("/last.omci")) else b""
        import struct
        hdr = struct.unpack(">16I", log[:64]) if len(log) >= 64 else (0,) * 16
        if want("foreign"):
            check("foreign_put", rc1 == 0 and j1["frames"] == 5 and rc2 == 6 and j2["code"] == "out-of-order" and rc3 == 0 and
                  j3["frames"] == len(F), "%r %r %r" % (j1, j2, j3))
            # the frames as a format-3 OMCI log (omci_log.h: 'OMLG', version 3, head = the record count) handed to the logger
            check("foreign_log", hdr[0] == 0x4F4D4C47 and hdr[1] == 3 and hdr[5] == len(F) and hdr[12] == 0, repr(hdr[:13]))
            st = os.stat(fdir)
            check("foreign_done", rcd == 0 and jd and jd["code"] == "foreign-done" and jd["frames"] == len(F) and
                  jd["path"] == "/tmp/omci-ng-foreign/session.txt" and txt == open(fix).read() and
                  jd["personal_data"] == "personal data: masked (no consent)" and (st.st_mode & 0o777) == 0o700 and
                  (os.stat(sess).st_mode & 0o777) == 0o600 and not os.path.exists(box.path("/tmp/omci-ng-foreign/session.omci")),
                  "%r %s" % (jd, errd[-200:]))
            check("foreign_no_canary", not none_of(outd + errd + txt), repr(none_of(outd + errd + txt)))
            # a second session replaces the first
            rcx, jx, _, _ = put(0, F[:2], sid="s2")
            check("foreign_replaces", rcx == 0 and jx["frames"] == 2 and not os.path.exists(sess), repr(jx))
            # the logger's export that does not say "masked": nothing kept; a failing export: refused; an own value: refused
            for m, code, name in (("nomask", "scrub-failed", "foreign_judged"), ("fail", "scrub-failed", "foreign_scrub_fails"),
                                  ("own", "own-value", "foreign_own_value")):
                open(mode, "w").write(m)
                rcm, jm, om, em = box.run("foreign", "done", "--input", "-", stdin='{"id":"s2"}')
                check(name, rcm == 6 and jm and jm["code"] == code and not os.path.exists(sess) and OWN_CANARY not in om + em and
                      (m != "own" or "the GPON serial of this unit" in jm["error"]), "%r" % jm)
            # back to the planted session for the model checks below
            open(mode, "w").write("ok")
            put(0, F[:5])
            put(1, F[5:])
            box.run("foreign", "done", "--input", "-", stdin='{"id":"s1"}')

    if want("model_dry") or want("model_post") or want("model_fallback"):
        sealed = os.path.join(fdir, "sealed.txt")
        src = box.path("/tmp/unreadable.bin")
        open(src, "wb").write(b"\x7fELF not a log " * 100)
        box.run("seal", "--in", src, "--out", sealed)

    def md(**kw):
        d = {"kind": "model_data", "device": "g010g_r", "consent": True, "session": "/tmp/omci-ng-foreign/session.txt"}
        d.update(kw)
        for k in ("session", "sealed"):
            if d.get(k):
                d[k] = box.path(d[k])
        return json.dumps({k: v for k, v in d.items() if v is not None})

    def mw(**kw):
        d = {"kind": "model_works", "consent": True, "model_report": MODEL_DOC}
        d.update(kw)
        return json.dumps({k: v for k, v in d.items() if v is not None})

    if want("model_dry"):
        rc, j, out, err = box.run("submit", "--dry-run", "--input", "-", stdin=md(sealed="/tmp/omci-ng-foreign/sealed.txt"))
        g = (j or {}).get("gist") or {}
        check("model_data_dry", rc == 0 and j["code"] == "dry-run" and j["labels"] == ["model-data", "model:g010g_r"] and
              j["title"].startswith("[Model data] g010g_r") and g.get("public") is False and
              g.get("files") == ["README.md", "details.json", "foreign_session.txt", "sealed.txt"] and
              (g.get("session_head") or "").startswith("# pon_watch --scrub-omci") and j["report"] is None and
              j["fallback"]["new_issue_url"], repr(j)[:600])
        check("model_data_dry_no_canary", not none_of(out + err), repr(none_of(out + err)))
        rc, j, out, err = box.run("submit", "--dry-run", "--input", "-", stdin=mw())
        check("model_works_dry", rc == 0 and j["labels"] == ["model-works", "model:g010g_r"] and j["gist"] is None and
              j["model_report_source"] == "input" and '"asked_unknown":[{"attr":"263.5","reads":2}]' in j["body"].replace(" ", "") and
              j["body"].startswith("g010g_r works on this line: 3 services delivered, 51.5 hours in service. The operator's own ONT "
                                   "is this model: yes.\n\n") and j["title"].startswith("[Model works] g010g_r"),
              repr(j)[:600])
        rc, j, out, err = box.run("submit", "--dry-run", "--input", "-", stdin=json.dumps({"kind": "model_works", "consent": True}))
        check("model_works_from_omng", rc == 0 and j and j["model_report_source"] == "omng" and j["labels"][1] == "model:g010g_r",
              repr(j)[:300])
        planted = dict(MODEL_DOC, note="x " + OWN_CANARY)
        rc, j, out, err = box.run("submit", "--dry-run", "--input", "-", stdin=mw(model_report=planted))
        check("model_works_own_value", rc == 6 and j and j["code"] == "own-value" and OWN_CANARY not in out + err, repr(j))
        rc, j, _, _ = box.run("submit", "--dry-run", "--input", "-", stdin=md(session="/tmp/unreadable.bin"))
        check("model_data_session_elsewhere", rc == 2 and j and j["code"] == "bad-input", repr(j))
        rc, j, _, _ = box.run("submit", "--dry-run", "--input", "-", stdin=md(session=None, sealed="/tmp/unreadable.bin"))
        check("model_data_not_sealed", rc == 2 and j and j["code"] == "bad-input", repr(j))
        rc, j, _, _ = box.run("submit", "--dry-run", "--input", "-", stdin=json.dumps({"kind": "model_data", "device": "g010g_r"}))
        check("model_data_nothing", rc == 2 and j and j["code"] == "bad-input", repr(j))

    if want("model_post"):
        open(box.path("/etc/omci_github.token"), "w").write(fg.TOKEN + "\nocto-owner\ngist,public_repo\n")
        os.chmod(box.path("/etc/omci_github.token"), 0o600)
        forget_last(box)
        state.reset()
        rc, j, out, err = box.run("submit", "--input", "-", stdin=mw())
        iss = [r for r in state.requests if r["method"] == "POST" and r["path"].endswith("/issues")]
        body = json.loads(iss[0]["body"]) if iss else {}
        check("model_works_post", rc == 0 and j and j["code"] == "posted" and j["gist"] is None and
              not any(r["path"] == "/gists" for r in state.requests) and body.get("labels") == ["model-works", "model:g010g_r"] and
              "```json" in body.get("body", ""), repr(j)[:300])
        forget_last(box)
        state.reset()
        rc, j, out, err = box.run("submit", "--input", "-", stdin=md(sealed="/tmp/omci-ng-foreign/sealed.txt"))
        gp = [r for r in state.requests if r["path"] == "/gists"]
        gdoc = json.loads(gp[0]["body"]) if gp else {}
        iss = [r for r in state.requests if r["method"] == "POST" and r["path"].endswith("/issues")]
        body = json.loads(iss[0]["body"]) if iss else {}
        files = gdoc.get("files", {})
        check("model_data_post", rc == 0 and j and j["code"] == "posted" and gdoc.get("public") is False and
              sorted(files) == ["README.md", "details.json", "foreign_session.txt", "sealed.txt"] and
              files["foreign_session.txt"]["content"] == open(fix).read() and
              files["sealed.txt"]["content"].startswith("MA5671A-SEALED-1\n") and
              body.get("labels") == ["model-data", "model:g010g_r"] and j["gist"]["url"] in body.get("body", ""), repr(j)[:300])
        allbytes = " ".join(r["body"].decode("latin1") if isinstance(r["body"], bytes) else str(r["body"]) for r in state.requests)
        check("model_post_no_canary", not none_of(out + err + allbytes), repr(none_of(out + err + allbytes)))

    if want("model_fallback"):
        rc, j, out, _ = box.run("fallback", "--input", "-", stdin=mw())
        check("model_works_fallback", rc == 0 and j and j["code"] == "fallback" and json.loads(j["document"]) == MODEL_DOC and
              "asked_unknown" not in j["new_issue_url"] and j["labels"] == ["model-works", "model:g010g_r"], repr(j)[:300])
        rc, j, out, _ = box.run("fallback", "--input", "-", stdin=md(sealed="/tmp/omci-ng-foreign/sealed.txt"))
        check("model_data_fallback", rc == 0 and j and [f["name"] for f in j["files"]] == ["foreign_session.txt", "sealed.txt"] and
              "PLANT" not in j["new_issue_url"], repr(j)[:300])


def pem_checks(pem, work):
    """the pinned roots file: exactly the measured roots, and the chains GitHub served verify against it"""
    if not pem or not os.path.isfile(pem):
        return check("pem_present", False, "no pinned PEM at %s" % pem)
    text = open(pem).read()
    certs = [c + "-----END CERTIFICATE-----\n" for c in text.split("-----END CERTIFICATE-----")[:-1]]
    fps = set()
    for c in certs:
        c = c[c.index("-----BEGIN CERTIFICATE-----"):]
        o = subprocess.run(["openssl", "x509", "-noout", "-fingerprint", "-sha256"], input=c, capture_output=True, text=True).stdout
        fps.add(o.strip().split("=", 1)[-1].replace(":", "").upper())
    check("pem_exact_roots", fps == set(PINNED), "fingerprints %r" % sorted(fps))
    fx = os.path.join(HERE, "fixtures")
    for f in sorted(os.listdir(fx)):
        chain = open(os.path.join(fx, f)).read()
        parts = [p + "-----END CERTIFICATE-----\n" for p in chain.split("-----END CERTIFICATE-----")[:-1]]
        leaf, inter = parts[0], "".join(parts[1:])
        lf, itf = os.path.join(work, "gh_leaf.pem"), os.path.join(work, "gh_inter.pem")
        open(lf, "w").write(leaf)
        open(itf, "w").write(inter)
        p = subprocess.run(["openssl", "verify", "-attime", CHAIN_DATE, "-CAfile", pem, "-untrusted", itf, lf],
                           capture_output=True, text=True)
        check("pem_verifies_" + f[:-4], p.returncode == 0, p.stdout + p.stderr)


def token_place():
    """the token and a pending login live where no backup, sysupgrade keep list or logger collection reads (omng_paths.h)"""
    import re
    h = open(os.path.join(HERE, "..", "..", "common", "omng_paths.h")).read()
    tok = re.search(r'#define OMNG_GH_TOKEN "([^"]+)"', h)
    pend = re.search(r'#define OMNG_GH_PENDING "([^"]+)"', h)
    t, p = tok and tok.group(1), pend and pend.group(1)
    kept = ("/etc/omci-ng/", "/etc/config/", "/var/run/omci-ng/", "/tmp/run/omci-ng/")
    check("token_place", bool(t and p) and t.startswith("/etc/") and not t.startswith(kept) and
          p.startswith("/var/run/") and not p.startswith(kept), "%r %r" % (t, p))


# ------------------------------------------------------------------------------------------- mutants
MUTANTS = [
    # (name, file, needle, replacement, the check that must fail)
    ("require_validation", "gh_net.c", "uclient_http_set_ssl_ctx(q.cl, g_ops, g_ctx, true);",
     "uclient_http_set_ssl_ctx(q.cl, g_ops, g_ctx, false);", "reach_untrusted"),
    ("cn_not_checked", "gh_net.c", "uclient_http_set_ssl_ctx(q.cl, g_ops, g_ctx, true);",
     "uclient_http_set_ssl_ctx(q.cl, g_ops, g_ctx, false);", "reach_otherhost"),
    # TASKS #796: a request that cannot be queued because the connection already failed — its verdict read from the
    # connection again (the TLS refusal inside uclient_connect answered "could not be finished")
    ("conn_verdict", "gh_net.c", "if (q->cl->error_code) conn_fail(q, q->cl->error_code);", "if (0) conn_fail(q, q->cl->error_code);",
     "reach_expired_early"),
    ("content_length", "gh_net.c", "uclient_http_set_header(q.cl, \"Content-Length\", cl);", "(void)cl;", "submit"),
    ("job_lock", "gh_issue.c", "if (fd < 0 || io_flock_timeout(fd, LOCK_EX, 2000)) {", "if (fd < 0) {", "job"),
    ("job_stopped", "gh_issue.c", "\telse if (action[0] && !running)\n", "\telse if (0)\n", "job"),
    ("consent", "gh_issue.c", "if (!dry && !in->consent)", "if (0)", "submit"),
    ("secret_gist", "gh_issue.c", "\\\"public\\\":false,\\\"files\\\":{", "\\\"public\\\":true,\\\"files\\\":{", "submit"),
    # a logger recording WITH consent: refused before it is asked to pack (not the judge of what is sent: report_judge's below)
    ("personal", "gh_issue.c", "return d.n && jv_get_s64(d, \"personal\", -1) == 0;", "return d.n;", "submit"),
    # r684 part RV1 (review C F1) — THE JUDGE: the archive's own INDEX.txt, read from the bytes sent
    ("report_judge", "gh_issue.c", "\tif (says != OMNG_REP_MASKED) {", "\tif (0) {", "report_judge"),
    ("report_judge_by_path", "gh_issue.c",       # the pre-RV1 shape: the index read by opening the path again after the digest
     "\t\tomng_rep_judge_feed(&jg, buf, (size_t)n);         /* the same bytes: the judge never opens the path */\n"
     "\t\ttotal += n;\n\t}\n",
     "\t\ttotal += n;\n\t}\n\t{ int g2 = open(path, O_RDONLY | O_CLOEXEC); long m2;\n"
     "\t  while (g2 >= 0 && (m2 = io_read_full(g2, buf, sizeof buf)) > 0) omng_rep_judge_feed(&jg, buf, (size_t)m2);\n"
     "\t  if (g2 >= 0) close(g2); }\n", "report_judge"),
    ("report_wait_fallback", "gh_issue.c", "\t\tif (!r->fresh) {", "\t\tif (0) {", "report_judge"),
    ("report_fresh_any_pid", "gh_issue.c", "if (d.n && jv_get_s64(d, \"pid\", 0) == pid && jv_get_s64(d, \"pack_seq\", -1) != seq0",
     "if (d.n && jv_get_s64(d, \"pack_seq\", -1) != seq0", "report_judge"),
    ("report_first_line", "omng_report.h", "\t\t\t\treturn OMNG_REP_INCLUDED;", "\t\t\t\t{ i += ll + 1; continue; }", "report_judge"),
    ("report_layout", "omng_report.h",
     "\tj->verdict = OMNG_REP_UNREADABLE;       /* INDEX.txt is the logger's first or second member, after README.md */",
     "\tj->skip = size + (512 - size % 512) % 512;", "report_judge"),
    ("report_value_prefix", "omng_report.h",
     "if (vl - 2 == sizeof OMNG_REPORT_PD_MASKED - 1 && !memcmp(v + 1, OMNG_REPORT_PD_MASKED, vl - 2)) return OMNG_REP_MASKED;",
     "if (vl - 2 >= 21 && !memcmp(v + 1, OMNG_REPORT_PD_MASKED, 21)) return OMNG_REP_MASKED;", "report_judge"),
    ("report_cut_short", "omng_report.h", "\tif (j->verdict == OMNG_REP_PENDING) j->verdict = OMNG_REP_UNREADABLE;\n\treturn j->verdict;",
     "\tif (j->verdict == OMNG_REP_PENDING) j->verdict = OMNG_REP_MASKED;\n\treturn j->verdict;", "report_judge"),
    ("token_mode", "gh_issue.c", "int r = io_replace_file(gh_p(OMNG_GH_TOKEN), b, (size_t)n, 0600);",
     "int r = io_replace_file(gh_p(OMNG_GH_TOKEN), b, (size_t)n, 0644);", "login"),
    ("verify_uri", "gh_issue.c", "if (!gh_user_code_ok(p.user_code) || !gh_verify_uri_ok(p.uri) || !p.device_code[0])",
     "if (!gh_user_code_ok(p.user_code) || !p.device_code[0])", "login_baduri"),
    ("forget_401", "gh_issue.c", "\t\t\texplicit_bzero(&t, sizeof t);\n\t\t\ttok_forget();\n", "\t\t\texplicit_bzero(&t, sizeof t);\n", "submit"),
    ("slow_down", "gh_issue.c", "p.interval = (iv > p.interval && iv <= 300) ? iv : p.interval + 5;", "(void)iv;", "login"),
    ("interval", "gh_issue.c", "if ((u64)p.next_ms > now) return pending_answer(&p, now);", "", "login"),
    ("token_print", "gh_issue.c", "put_str(\"account\", in ? t.account : NULL);", "put_str(\"account\", in ? t.token : NULL);", "login"),
    ("low_profile", "gh_pure.c", "\tsb_puts(sb, \"\\n---\\nSent from", "\tgh_details_text(sb, in);\n\tsb_puts(sb, \"\\n---\\nSent from", "submit"),
]


def run_mutants(args):
    top = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
    bad = 0
    for name, f, needle, repl, check_name in MUTANTS:
        d = os.path.join(args.work, "mut_" + name)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
        for g in os.listdir(os.path.join(HERE, "..")):
            if g.endswith((".c", ".h")):
                shutil.copy(os.path.join(HERE, "..", g), d)
        # the report judge (src/common): gh_issue.c includes it by name, so this copy beside it is the one compiled
        shutil.copy(os.path.join(HERE, "..", "..", "common", "omng_report.h"), d)
        src = open(os.path.join(d, f)).read()
        if src.count(needle) != 1:
            print("BROKEN PROBE: mutant %s: its needle is in %s %d times (want 1)" % (name, f, src.count(needle)))
            bad += 1
            continue
        open(os.path.join(d, f), "w").write(src.replace(needle, repl))
        mk = ["make", "-C", top, "gh-issue-mut", "GH_MUT_DIR=" + d, "GH_MUT_OUT=" + os.path.join(d, "gh_issue")] + \
            (args.make_vars.split() if args.make_vars else [])
        p = subprocess.run(mk, capture_output=True, text=True)
        if p.returncode:
            print("BROKEN PROBE: mutant %s does not build:\n%s" % (name, p.stderr[-2000:]))
            bad += 1
            continue
        sub = [sys.executable, os.path.realpath(__file__), "--prog", os.path.join(d, "gh_issue"), "--rootfs", args.rootfs,
               "--work", os.path.join(d, "w"), "-k", check_name] + (["--libs", args.libs] if args.libs else [])
        p = subprocess.run(sub, capture_output=True, text=True, timeout=900)
        caught = p.returncode == 1
        print(("caught " if caught else "MISSED ") + name + " (by " + check_name + ")")
        if not caught:
            bad += 1
            print(p.stdout[-3000:])
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--prog")
    ap.add_argument("--rootfs", required=True)
    ap.add_argument("--pem")
    ap.add_argument("--libs", help="a directory with libustream-ssl.so / libuclient.so to use instead of the image's")
    ap.add_argument("--work", required=True)
    ap.add_argument("-k", dest="only")
    ap.add_argument("--mutants", action="store_true")
    ap.add_argument("--make-vars", default="")
    ap.add_argument("--inner", action="store_true", help=argparse.SUPPRESS)
    args = ap.parse_args()
    for tool in ("qemu-mips-static", "unshare", "openssl", "ip"):
        if not shutil.which(tool):
            print("BROKEN PROBE: %s not found" % tool)
            return 2
    if not os.path.isfile(os.path.join(args.rootfs, "lib/libustream-ssl.so")):
        print("BROKEN PROBE: %s holds no libustream-ssl.so (an image rootfs is needed)" % args.rootfs)
        return 2
    os.makedirs(args.work, exist_ok=True)
    if args.mutants:
        return run_mutants(args)
    if not args.inner:
        p = subprocess.run(["unshare", "-rn", sys.executable, os.path.realpath(__file__), "--inner"] + sys.argv[1:])
        return p.returncode
    netns_setup()
    pki = make_pki(os.path.join(args.work, "pki"))
    box = Box(args, args.work)
    box.build(pki)
    state = fg.State()
    if not args.only and args.pem:
        pem_checks(args.pem, args.work)
    if not args.only:
        token_place()
    checks(box, pki, state, args.only)
    print("%d failed: %s" % (len(FAILS), " ".join(FAILS)) if FAILS else "all passed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
