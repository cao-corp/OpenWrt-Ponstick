# SPDX-License-Identifier: GPL-2.0-only
"""cases/ocal.py - the vendor `ocal` GPON Optic Calibration CLI (TASKS #589 step 7, W793).

Self-registering tool module. ocal is a lib_cli pipe DAEMON: it opens /dev/optic0, creates /tmp/pipe/ocal_{0,1,2}_*
FIFOs and serves them. Both the VENDOR ELF (with the fakedev shim injected, + its libcli/libuci/librt/libubox deps)
and OUR static re-implementation (build/mips/ocal_test) are started as a daemon under qemu, driven PER VERB over the
ocal_0 FIFO, and compared on: (1) the /dev/optic0 ioctl stream recorded to /out/ioctl.log, SEQ-STRIPPED (the per-process
sequence counter is a recorder artefact, not behaviour); (2) the ack reply bytes (float-aware for %f fields); (3) files
written; (4) the daemon's STDOUT, read from a raw pty per command — the vendor's gated debug printer "OCAL ERR: ..." (W843);
(5) its STDERR, read from a pipe per command — the vendor goi loader's ungated printer (W845: "Can't read default GOI config
...", "goi_config_load error -1", "<file>: ignoring line ...", "Can't read laser age, assuming 0", ...); (6) the SIGTERM
exit. ocal_test_mut1 (ocal_bert_get reads the wrong struct offset) MUST diverge on the ack axis; ocal_test_mut_gate /
ocal_test_mut_text (the printer's level test made signed / one text changed) on the stdout axis; the W845 mutants (fit /
restore gate / stderr text) on any axis. W843 added the error paths (control_force: each verb with each of its requests
failing; FORCE_AT_CASES: one call failing), the level gate (LEVEL_STEPS) and fixture-reached paths (FIXTURE_CASES); W845
the MPD characterisation on a fake laser (MCG_CASES, fixtures from cases/_ocal_mcg.py), the stderr axis, the CSV table
verbs and the goi loader on populated files (TABLE_CASES; the harness's /bin/sh answers per invocation, fix/sh.stdout.<n>)
and ocal_optic_drv_init on populated calibrations (control_odi: the goi engine's sanitizer and config_apply, the GOI
status poll; the goi_table_set rows through fakedev's / ocal_sim's tableset dump, enabled by fix/tblset).

Scope: all 77 verbs are driven (OCAL_CASES + the controls). What stays different from the vendor, and why, is DEVIATIONS
§G "ocal" — each such axis is masked here by name, never by a blanket skip.
"""
import atexit, os, re, select, shutil, signal, subprocess, termios, threading, time

# 2026-10-21: the vendor ocal daemon LEAKED — pairs of `mips-binfmt-P /ocal` re-parented to init, hours after their run (W845's
# runs left five pairs). Stopping only the Popen pid misses a process the daemon forked. Every daemon now runs in its own session,
# stop() signals the whole group AND anything still chrooted into its tree (/proc/<pid>/root), and an atexit pass does the same
# for every tree this run used — so a harness that dies mid-run leaves nothing either.
_TREES = set()


def _rooted_at(root):
    """pids whose root directory is the chroot tree `root`"""
    want, out = os.path.realpath(root), []
    for d in os.listdir("/proc"):
        if d.isdigit():
            try:
                if os.path.realpath(os.readlink("/proc/%s/root" % d)) == want:
                    out.append(int(d))
            except OSError:
                pass
    return out


def _reap_rooted(root):
    """SIGKILL every process still chrooted into `root`; returns how many there were"""
    pids = _rooted_at(root)
    for pid in pids:
        try:
            os.kill(pid, signal.SIGKILL)
        except OSError:
            pass
    return len(pids)


@atexit.register
def _reap_all():
    for r in list(_TREES):
        _reap_rooted(r)

S2_EXTRA_LIBS = ("librt.so.0", "libuci.so", "libubox.so", "libblobmsg_json.so", "libjson_script.so")
S2_USR_LIBS = ("libcli.so.1", "libcli.so.1.0.0")

# getter ioctl reqs that need a distinct-byte fixture so the reply is non-trivial and the mutant bites.
GETTER_REQS = ("4002cb03", "400ccd05", "4004cf0b", "4004cd07", "4004ca01", "4004d005",
               # Tier 2 GET-with-arg device reads (distinct-byte fixtures so replies are non-trivial)
               "4064cc01", "c005d01b", "4001d01d", "c005d017", "4001d019", "c00cd029",
               # Group A: the powerlevel==3 target/gainref _IOR (mtg/mts/mgrs read this)
               "4010d021",
               # FLOAT tier reads (W793 finish): rssi/apd avg-current, actual ith/se, goi ranges, laser bias/mod,
               # the mpd offset read (mgf). Distinct bytes -> a non-trivial %f so the float comparator + mis-scale
               # mutant have something to bite.
               "c005d02f", "4018cf0d", "4008c911", "4002d011", "4002d013", "400cd025",
               # target_level (tlg) 8-B reply, and the three cfratio reads (cfrg).
               "c008d03d", "4004d004", "4004cf09", "c006d037",
               # tscal_ref (trg): the 54-B MM config read (BE16@0 non-zero so the formula is exercised).
               "4036cb01")

CMD_RE = re.compile(r"^\d+ (.*)$")
# the vendor's IFXOS starts each pipe thread at priority 40; without CAP_SYS_NICE (the harness runs under `unshare -r`)
# that fails and IFXOS prints this to stdout, with a pid — an environment artefact (root on the unit succeeds), not ocal.
_IFXOS_PRIO_RE = re.compile(rb"IFXOS ERROR - Thread, Set of new priority \d+ failed \(pid \d+ / thread \d+\)\n")   # strip the leading per-process sequence number from each ioctl.log line
_FLOAT_RE = re.compile(rb"^([A-Za-z0-9_]+)=(-?\d+\.\d+)$")


def ack_equal(v, o):
    """OURS-vs-vendor ack compare. Byte-exact everywhere EXCEPT `<name>=<float>` pairs, where musl's %f and the
    shipped uClibc 0.9.33 %f may differ in the LAST place (W793 §G: ocal %f ULP). Those are compared numerically with
    a tolerance of one unit in the 6th fraction digit (%f's fixed precision); a mis-scale is far outside it."""
    if v == o:
        return True
    vt, ot = v.split(b" "), o.split(b" ")
    if len(vt) != len(ot):
        return False
    for a, b in zip(vt, ot):
        if a == b:
            continue
        ma, mb = _FLOAT_RE.match(a), _FLOAT_RE.match(b)
        if not (ma and mb) or ma.group(1) != mb.group(1):
            return False
        try:
            fa, fb = float(ma.group(2)), float(mb.group(2))
        except ValueError:
            return False
        if abs(fa - fb) > 1.5e-6:          # one ULP of the 6-digit %f (faithful musl<->uClibc last-place tolerance)
            return False
    return True


def seq_strip(blob):
    out = []
    for line in blob.decode("latin1").splitlines():
        m = CMD_RE.match(line)
        out.append(m.group(1) if m else line)
    return "\n".join(out)


def ocal_fixtures(tree):
    base = tree.p("fix/ior")
    os.makedirs(base, exist_ok=True)
    for rq in GETTER_REQS:
        open(os.path.join(base, rq + ".bin"), "wb").write(bytes((i + 1) & 0xff for i in range(256)))


# NB: NO fw_setenv stub is placed, and css's SET path is not driven (only its reject / help paths, below).
# ocal_calibration_status_set (css) is fail-closed (W523): the vendor execlp()s a bare "fw_setenv" (PATH /bin:/usr/bin); OURS
# writes the literal goi_calibrated in process through omng_env.h's write sequence since W1363 (until then it spawned the
# ABSOLUTE /usr/sbin/fw_setenv, which qemu-user could not nested-exec from proc_spawn's clone(CLONE_VM|CLONE_VFORK): measured,
# empty stublog, errorcode=-1). The trees here hold no U-Boot env, and the vendor's failed execlp leaves a lingering qemu child
# that hangs the daemon's SIGTERM drain; css's write is proven by test-ocal-css instead (the handler for real on a file env:
# only goi_calibrated ever changes). (§G: ocal mtd1 fail-close.)


def place_vendor(a, build, workroot, tag):
    t = Tree(a, build, os.path.join(workroot, tag))
    s2 = os.path.realpath(a.stock2)
    for lib in S2_EXTRA_LIBS:
        src = os.path.join(s2, "lib", lib)
        if not os.path.isfile(src):
            broken("stock2 lib/%s not found" % lib)
        shutil.copyfile(src, t.p("lib/" + lib))
    os.makedirs(t.p("usr/lib"), exist_ok=True)
    for lib in S2_USR_LIBS:
        shutil.copyfile(os.path.join(s2, "usr/lib", lib), t.p("usr/lib/" + lib))
    open(t.p("etc/config/goi_config"), "w").close() if os.path.isdir(t.p("etc/config")) else None
    os.makedirs(t.p("etc/config"), exist_ok=True)
    os.makedirs(t.p("etc/optic"), exist_ok=True)   # the table verbs write/read /etc/optic CSVs (W793 finish)
    open(t.p("etc/config/goi_config"), "w").close()
    t.put_vendor("ocal", "ocal", inject=True)
    ocal_fixtures(t)
    return t


def place_ours(a, build, workroot, tag, our_elf):
    t = Tree(a, build, os.path.join(workroot, tag))
    os.makedirs(t.p("etc/config"), exist_ok=True)
    os.makedirs(t.p("etc/optic"), exist_ok=True)   # the table verbs write/read /etc/optic CSVs (W793 finish)
    # W855: ours takes its single-instance lock in /var/run/omci-ng (a tmpfs on the unit, always there); without the
    # directory it says on stderr that a second copy would not be refused — the unit's layout, so that line does not
    # appear (the vendor takes no lock; /var/run is outside the compared /tmp and /out)
    os.makedirs(t.p("var/run"), exist_ok=True)
    open(t.p("etc/config/goi_config"), "w").close()
    shutil.copyfile(our_elf, t.p("ocal"))
    os.chmod(t.p("ocal"), 0o755)
    ocal_fixtures(t)
    return t


class Daemon:
    """a running ocal daemon (vendor or ours) in a chroot; drive() sends one command over ocal_0 and returns the reply."""
    def __init__(self, tree, elf_rel):
        self.t = tree
        self.cmd0 = tree.p("tmp/pipe/ocal_0_cmd")
        self.ack0 = tree.p("tmp/pipe/ocal_0_ack")
        # W843: the daemon's STDOUT is a pty (raw: no \n -> \r\n), so both C libraries line-buffer it (uClibc and musl
        # make a tty's stdout line-buffered) and every debug-printer line ("OCAL ERR: ...", printf + vprintf) reaches
        # us as the verb runs. On a pipe both full-buffer and SIGTERM (default disposition) discards the buffer, so
        # until W843 the vendor's stdout was never observed at all (both sides read b"").
        self.mfd, sfd = os.openpty()
        at = termios.tcgetattr(sfd)
        at[1] &= ~termios.OPOST
        termios.tcsetattr(sfd, termios.TCSANOW, at)
        # W845: STDERR is a pipe read per command (both C libraries leave stderr unbuffered, so each fprintf/vfprintf
        # reaches the pipe as the verb runs) — the vendor's ungated goi-engine printer (fn pointer @0x42a710 ->
        # vfprintf(stderr) @0x40acb8) writes there. Until W845 it was read only at SIGTERM and never compared.
        self.efd, efd_w = os.pipe()
        os.set_blocking(self.efd, False)
        _TREES.add(tree.R)
        self.srv = box_popen(tree, ["/" + elf_rel], stdin=subprocess.DEVNULL, stdout=sfd, stderr=efd_w)
        os.close(sfd)
        os.close(efd_w)
        self.late = 0
        self.last = None
        for _ in range(400):                       # BOTH FIFOs: the vendor creates the ack FIFO after the cmd one, and a
            if os.path.exists(self.cmd0) and os.path.exists(self.ack0):     # drive() right after start raced it (W835)
                break
            if self.srv.poll() is not None:
                broken("ocal daemon exited before binding the FIFOs (rc %s, stderr %r)"
                       % (self.srv.returncode, self._drain_err()[:200]))
            time.sleep(0.02)
        if not (os.path.exists(self.cmd0) and os.path.exists(self.ack0)):
            broken("ocal daemon never bound %s / %s" % (self.cmd0, self.ack0))

    def drive(self, cmd, timeout=8.0):
        """truncate the ioctl log, send `cmd` on ocal_0_cmd, read the reply from ocal_0_ack to EOF, return axes
        (+ "stdout": what the daemon printed on its stdout while serving this command — the debug printer)."""
        open(self.t.p("out/ioctl.log"), "w").close()
        # bytes that reach the pty only now belong to the PREVIOUS command: added to its axes and counted as late —
        # each control ends with a check that none were (a late byte compared after its pair = a missed comparison)
        stray = _IFXOS_PRIO_RE.sub(b"", self._drain(0.0))
        if stray:
            self.late += len(stray)
            if self.last is not None:
                self.last["stdout"] += stray
        stray = self._drain_err()
        if stray:
            self.late += len(stray)
            if self.last is not None:
                self.last["stderr"] += stray
        # a daemon thread does the blocking write-open of the cmd FIFO (it rendezvous with the server's read-open)
        def wr():
            try:
                with open(self.cmd0, "w") as f:
                    f.write(cmd + "\n")
            except OSError:
                pass
        th = threading.Thread(target=wr, daemon=True)
        th.start()
        reply = b""
        got = False
        try:
            afd = os.open(self.ack0, os.O_RDONLY | os.O_NONBLOCK)
            deadline = time.time() + timeout
            while time.time() < deadline:
                r, _, _ = select.select([afd], [], [], 0.3)
                if not r:
                    continue
                chunk = os.read(afd, 65536)
                if chunk == b"":
                    if got:
                        break
                    time.sleep(0.03)
                    continue
                got = True
                reply += chunk
            os.close(afd)
        except OSError as e:
            reply = ("<ackerr %s>" % e).encode()
        th.join(timeout=1)
        ioctl = seq_strip(read_bytes(self.t.p("out/ioctl.log")))
        # the printer runs before the handler formats its reply, so its bytes are written to the pty before the ack hits
        # EOF; the quiet window covers the tty layer's deferred slave->master push (late bytes are caught, see above).
        out = _IFXOS_PRIO_RE.sub(b"", self._drain(0.03))
        err = self._drain_err()                 # after the stdout window: stderr is unbuffered, written before the ack
        self.last = {"ioctl": ioctl, "ack": reply, "files": self._files(), "no_reply": not got, "stdout": out,
                     "stderr": err}
        return self.last

    def _drain(self, quiet):
        """read the pty master until it stays quiet for `quiet` s (0: whatever is buffered now)."""
        buf = b""
        while True:
            r, _, _ = select.select([self.mfd], [], [], quiet)
            if not r:
                return buf
            try:
                chunk = os.read(self.mfd, 65536)
            except OSError:                    # EIO: the slave side is gone (daemon exited)
                return buf
            if not chunk:
                return buf
            buf += chunk

    def _drain_err(self):
        """whatever the daemon has written to its stderr pipe so far (non-blocking)."""
        buf = b""
        while True:
            try:
                chunk = os.read(self.efd, 65536)
            except BlockingIOError:
                return buf
            except OSError:
                return buf
            if not chunk:
                return buf
            buf += chunk

    def _files(self):
        out = {}
        for base in ("tmp", "out", "etc/config", "etc/optic"):
            d = self.t.p(base)
            if not os.path.isdir(d):
                continue
            for n in sorted(os.listdir(d)):
                if base == "out" and n in ("ioctl.log", "stublog", "acklog"):
                    continue
                fp = os.path.join(d, n)
                if os.path.isfile(fp):
                    out["%s/%s" % (base, n)] = open(fp, "rb").read()
        return out

    def timely(self, tag):
        """the check every control ends with: no stdout byte arrived after its command had been compared"""
        check("ocal.%s.stdout_timely" % tag, self.late == 0,
              "%d stdout/stderr byte(s) arrived only after their command — raise drive()'s quiet window" % self.late)

    def stop(self):
        self.timely(os.path.basename(os.path.normpath(self.t.R)))
        try:
            os.killpg(self.srv.pid, signal.SIGTERM)    # the whole session: a child the daemon forked included
        except OSError:
            self.srv.send_signal(signal.SIGTERM)
        try:
            self.srv.wait(timeout=6)
            rc = self.srv.returncode
        except subprocess.TimeoutExpired:
            try:
                os.killpg(self.srv.pid, signal.SIGKILL)
            except OSError:
                self.srv.kill()
            self.srv.wait()
            rc = None
        left = 0
        for _ in range(20):                        # anything still chrooted into this tree (a setsid()ed child escapes the group)
            left = len(_rooted_at(self.t.R))
            if not left:
                break
            time.sleep(0.05)
        killed = _reap_rooted(self.t.R) if left else 0
        check("ocal.%s.no_leak" % os.path.basename(os.path.normpath(self.t.R)), killed == 0,
              "%d process(es) still ran in the daemon's tree after its stop (killed now)" % killed)
        out = self._drain(0.0)
        err = self._drain_err()
        os.close(self.mfd)
        os.close(self.efd)
        return {"stdout": out, "stderr": err, "rc": rc}


# (name, command). Tier 1: scalar setters/getters/actions, the built-ins, -h, and parse rejects.
OCAL_CASES = [
    ("bls",        "ocalbls 1"),
    ("bms",        "ocalbms 2"),
    ("tgs",        "ocaltgs 42"),
    ("las",        "ocallas 777"),
    ("mccs",       "ocalmccs 0 7"),
    ("mgs",        "ocalmgs 0 2"),
    ("dae",        "ocaldae"),
    ("dad",        "ocaldad"),
    ("odi",        "ocalodi"),
    ("tg",         "ocaltg"),
    ("bg",         "ocalbg"),
    ("blg",        "ocalblg"),
    ("bmg",        "ocalbmg"),
    ("tgg",        "ocaltgg"),
    ("lag",        "ocallag"),
    ("bls_h",      "ocalbls -h"),
    ("tg_h",       "ocaltg -h"),
    ("mccs_h",     "ocalmccs -h"),
    ("bls_reject", "ocalbls"),
    ("mccs_reject","ocalmccs 0"),
    ("help",       "help"),
    ("what",       "what"),
    ("unknown",    "nosuchverb x y"),
    # ---- Tier 2: scalar req-select setters, the userland dbg-lvl var, calibration_ready, GET-with-arg getters ----
    ("brs",        "ocalbrs 1"),
    ("brs0",       "ocalbrs 0"),
    ("de",         "ocalde 1"),
    ("de0",        "ocalde 0"),
    ("dlg",        "ocaldlg"),
    ("dls2",       "ocaldls 2"),
    ("dlg_after",  "ocaldlg"),
    ("dls_rej",    "ocaldls 5"),
    ("cr",         "ocalcr"),
    ("mccg0",      "ocalmccg 0"),
    ("mccg3",      "ocalmccg 3"),
    ("mgg2",       "ocalmgg 2"),
    ("mgg3",       "ocalmgg 3"),
    ("brs_h",      "ocalbrs -h"),
    ("mccg_h",     "ocalmccg -h"),
    ("mccg_rej",   "ocalmccg"),
    ("dlg_h",      "ocaldlg -h"),
    # ---- clk cfg (constant -99) and the version getters ----
    ("ccg",        "ocalccg"),
    ("ccs",        "ocalccs 1 48000000"),
    ("ccs_rej",    "ocalccs 1"),
    ("vig",        "vig"),
    ("vig_long",   "version_information_get"),
    ("ccg_h",      "ocalccg -h"),
    ("vig_h",      "vig -h"),
    # ---- mpd_level_get (clean single ioctl) and calibration_status_get (fw_printenv popen -> empty under the stub) ----
    ("mlg",        "ocalmlg 2"),
    ("mlg0",       "ocalmlg 0"),
    ("csg",        "ocalcsg"),
    ("mlg_h",      "ocalmlg -h"),
    ("csg_h",      "ocalcsg -h"),
    ("svg",        "ocalsvg"),
    ("svg_h",      "ocalsvg -h"),
    # calibration_status_set (css) SET path ("ocalcss N"): NOT driven — the vendor's fork+exec of fw_setenv cannot run here
    # (MEASURED): WITHOUT a stub its failed execlp leaves a lingering qemu child that HANGS the daemon's SIGTERM drain, and
    # these trees hold no U-Boot env for OURS (in process since W1363; test-ocal-css runs it on a file env). So only the
    # parse-reject + help paths of css are driven (the handler itself is wired, fail-closed; §G).
    ("css_rej",    "ocalcss"),
    ("css_h",      "ocalcss -h"),
    # ---- Group A: bert_set, mpd target/gainref (powerlevel==3 reproducible path), current_level_get averaging loop ----
    ("bs7",        "ocalbs 7"),       # bert_state != 1 -> BERT_GET read, first word != 1 -> no second ioctl
    ("bs1",        "ocalbs 1"),       # bert_state == 1 -> _IO 0x2000cd09
    ("bs0",        "ocalbs 0"),       # bert_state == 0 (!= 1) -> BERT_GET read
    ("mtg3",       "ocalmtg 3"),      # powerlevel==3 -> _IOR 0x4010d021
    ("mtg4",       "ocalmtg 4"),      # powerlevel>3  -> -22, zeroed fields (no ioctl)
    ("mts3",       "ocalmts 3 100 200"),   # GET _IOR 0x4010d021 + SET _IOW 0x8010d020
    ("mgrs3",      "ocalmgrs 3 111 222"),  # GET _IOR 0x4010d021 + SET _IOW 0x8010d020 (different field map)
    ("clg",        "ocalclg 2 0"),    # five 0xc00cd029 reads, identical samples -> level_p0/p1 no float
    ("bs_h",       "ocalbs -h"),
    ("bs_rej",     "ocalbs"),
    ("mtg_h",      "ocalmtg -h"),
    ("mts_h",      "ocalmts -h"),
    ("mts_rej",    "ocalmts 1"),
    ("mgrs_h",     "ocalmgrs -h"),
    ("clg_h",      "ocalclg -h"),
    # ---- FLOAT tier (W793 finish): the %f device-read getters (ocal_cal.c), the two -99 clk
    #      verbs, offset-find (one _IO) and the fixed gain-find sequence. The %f fields are compared ULP-tolerant. ----
    ("racg",       "ocalracg"),       # BE16@0(0xc005d02f, req[0]=0x0a) / 16384
    ("acg",        "ocalacg"),        # APD enable + the shared avg-current read
    ("alg",        "ocalalg"),        # APD disable + the shared avg-current read
    ("aisg",       "ocalaisg"),       # ith = BE16@12/256, se = BE16@14/64 (0x4018cf0d, 24 B)
    ("grg",        "ocalgrg"),        # ibias_min = BE16@4/256, imod_min = BE16@6/256 (0x4008c911, 8 B)
    ("lcg",        "ocallcg"),        # bias = BE16@0(0x4002d011)/256, mod = BE16@0(0x4002d013)/256
    ("clkg",       "ocalclkg"),       # no ioctl -> errorcode -99, clk_div_factor 0.0
    ("cs",         "ocalcs 2.0"),     # parse float, no ioctl -> errorcode -99
    ("mof",        "ocalmof"),        # single _IO 0x2000d026
    ("mgf",        "ocalmgf 0"),      # debug_en; sel->0x8001d018; 2->0x8001d01c; find; 0x400cd025; 0xc00cd029
    ("racg_h",     "ocalracg -h"),
    ("aisg_h",     "ocalaisg -h"),
    ("clkg_h",     "ocalclkg -h"),
    ("cs_h",       "ocalcs -h"),
    ("cs_rej",     "ocalcs"),
    ("mof_h",      "ocalmof -h"),
    ("mgf_h",      "ocalmgf -h"),
    ("mgf_rej",    "ocalmgf"),
    # ---- FLOAT tier cont'd: target_level (4 floats -> 8-B BE16x4 request), cfratio (3 reads, /512), laser_current_set
    #      (reads loopmode then -1 under the fakedev). ----
    ("tlg",        "ocaltlg 1.0 2.0 1.0 2.0"),   # request 0100 0200 0100 0200; level_p0/p1 = int16 BE@0/@2
    ("tlg_h",      "ocaltlg -h"),
    ("tlg_rej",    "ocaltlg 1.0"),
    ("cfrg",       "ocalcfrg"),
    ("cfrg_h",     "ocalcfrg -h"),
    ("lcs",        "ocallcs 1.0 2.0"),           # one loopmode read -> errorcode -1 (§G: set needs an armed laser)
    ("lcs_h",      "ocallcs -h"),
    ("lcs_rej",    "ocallcs 1.0"),
    # ---- APD settle-loop verbs (100 ADC reads under the fakedev, 0x4002d02d UN-fixtured so it never converges) ----
    ("adg",        "ocaladg 20 0.001"),          # APD enable; DAC=20*32; 100x read 0x4002d02d; -> errorcode -1
    ("abg",        "ocalabg 0.001 20 0.1 40"),   # debug_en; APD enable; DAC=20*32; 100x read; -> errorcode -3
    ("adg_h",      "ocaladg -h"),
    ("adg_rej",    "ocaladg 20"),
    ("abg_h",      "ocalabg -h"),
    ("abg_rej",    "ocalabg 1 2 3"),
    # ---- MPD measurement-poll verbs (loop mode never clears under the fakedev -> 100 polls -> -1, outputs 0) ----
    ("lg",         "ocallg 1.0 2.0 0 0"),        # poll only; errorcode -1, all outputs 0
    ("ltg",        "ocalltg 0.1 0.01 5.0"),      # debug_en; offset_find; 0x400cd025; 5-read preamble; poll -> -1
    ("lg_h",       "ocallg -h"),
    ("lg_rej",     "ocallg 1.0 2.0"),
    ("ltg_h",      "ocalltg -h"),
    ("ltg_rej",    "ocalltg 0.1"),
    ("mcg",        "ocalmcg 0 0.1 0.01 5.0 0"),   # 5-read preamble + poll -> -1; ack-SKIP (uninit zero_p0/p1 §G)
    ("mcg_h",      "ocalmcg -h"),
    ("mcg_rej",    "ocalmcg 0 0.1"),
    ("trg",        "ocaltrg 100"),                # temp_scale_ref = M*T/(P*2048) = 258*100/(258*2048) = 0.048828
    ("trg_h",      "ocaltrg -h"),
    ("trg_rej",    "ocaltrg"),
    # ---- TABLE tier (W793 finish): the CSV-backed laserref/vapd/factor/temptrans table engine (NO ioctls). Empty
    #      /etc/optic state: delete writes header-only CSVs; vti depends on the vapd CSV existing; lter/vter leak
    #      uninit stack (ACK-SKIP §G); table_write's factory data path is §G (driven via -h + no-arg reject). The
    #      ORDER is load-bearing: vti_pre (no vapd CSV -> -1) then vted (writes it) then vti (-> 0). ----
    ("vti_pre",    "ocalvti"),                               # no vapd CSV yet -> errorcode -1
    ("ltei_pre",   "ocalltei"),                              # no laserref CSV yet -> errorcode -1
    ("lted",       "ocallted 100"),                          # writes goi_table_laser_ref.csv + _base.csv (header) -> 0
    ("vted",       "ocalvted 100"),                          # writes goi_table_vapd_bd.csv (header) -> 0
    ("vti",        "ocalvti"),                               # vapd CSV now exists -> errorcode 0
    ("ltei",       "ocalltei"),                              # laserref CSV now exists -> errorcode 0
    ("lts",        "ocallts"),                               # size 0 (header-only / 0 data rows)
    ("vts",        "ocalvts"),                               # size 0
    ("lti",        "ocallti 6 goi_table_laser_ref"),         # temp_ working file absent -> -1 (§G success path)
    ("ltew",       "ocalltew 100 0.5 0.3 0"),                # -1 (§G working table)
    ("vtew",       "ocalvtew 100 2.0"),                      # -1 (§G)
    ("ltr",        "ocalltr goi_table_laser_ref 0 100"),     # -1 + nFormat=(temp,ith,se,age) nData=""
    ("vtr",        "ocalvtr goi_table_vapd_bd 0 100"),       # -1 + nFormat=(temp,vref)
    ("ttr",        "ocalttr goi_table_text_corr 0 100"),     # -1 + nFormat=(temp,temp_corr)
    ("ftr",        "ocalftr 3 goi_table_rssi1490_corr 0 100"),  # -1 + nFormat=(temp,corr_factor)
    ("lter",       "ocallter 0"),                            # ACK-SKIP: uninit stack entry read (§G)
    ("vter",       "ocalvter 0"),                            # ACK-SKIP: uninit stack entry read (§G)
    ("ltw",        "ocalltw"),                               # no-arg -> usage (§G data path)
    ("vtw",        "ocalvtw"),
    ("ttw",        "ocalttw"),
    ("ftw",        "ocalftw"),
    ("lts_h",      "ocallts -h"),  ("vts_h",  "ocalvts -h"),  ("lti_h",  "ocallti -h"),  ("vti_h",  "ocalvti -h"),
    ("ltei_h",     "ocalltei -h"), ("ltew_h", "ocalltew -h"), ("vtew_h", "ocalvtew -h"),
    ("lter_h",     "ocallter -h"), ("vter_h", "ocalvter -h"), ("lted_h", "ocallted -h"), ("vted_h", "ocalvted -h"),
    ("ltr_h",      "ocalltr -h"),  ("vtr_h",  "ocalvtr -h"),  ("ttr_h",  "ocalttr -h"),  ("ftr_h",  "ocalftr -h"),
    ("ltw_h",      "ocalltw -h"),  ("vtw_h",  "ocalvtw -h"),  ("ttw_h",  "ocalttw -h"),  ("ftw_h",  "ocalftw -h"),
    ("lti_rej",    "ocallti"), ("ltew_rej", "ocalltew 1"), ("vtew_rej", "ocalvtew"),
    ("ltr_rej",    "ocalltr"), ("ftr_rej",  "ocalftr 3"),
    # ---- Group C: uci cfg get/set/next + cal data version, over /etc/config/goi_{config,defaults} ----
    ("cfgg",       "ocalcfgg nope.nope"),      # reads goi_defaults (absent) -> -1, empty
    ("cfgg_h",     "ocalcfgg -h"),
    ("cfgg_rej",   "ocalcfgg"),
    ("cdvg",       "ocalcdvg"),                # reads goi_defaults (absent) -> -1, empty fields
    ("cdvg_h",     "ocalcdvg -h"),
    ("cng0",       "ocalcng 0 measurement"),             # not found -> first option entry = measurement.V0K_Tref
    ("cng_opt",    "ocalcng 0 measurement.V0K_Tref"),    # matches last entry -> errorcode 1
    ("cng_def1",   "ocalcng 1 measurement"),             # goi_defaults absent -> errorcode 1
    ("cng_h",      "ocalcng -h"),
    ("cng_rej",    "ocalcng"),
    ("cdvs",       "ocalcdvs 2026-01-01T12:00 1.2.3"),   # image_version popen empty -> -1, no write
    ("cdvs_h",     "ocalcdvs -h"),
    ("cfgs_h",     "ocalcfgs -h"),
    ("cfgs_rej",   "ocalcfgs"),
    # ---- W843: arms the error-path port added (each also swept by control_force when it issues ioctls) ----
    ("mccs_pl3",   "ocalmccs 3 7"),             # powerlevel 3: the 1-byte DBG set 0x8001d01c
    ("mccs_pl4",   "ocalmccs 4 7"),             # powerlevel > 3: -22, no ioctl
    ("mgs_pl3",    "ocalmgs 3 2"),              # 0x8001d018
    ("mgs_pl5",    "ocalmgs 5 2"),
    ("adg_frac",   "ocaladg 1.3 0.001"),        # the DAC scale (x512, not x32): 665 = 0x0299 vs 41 = 0x29
    ("ltr_wide",   "ocalltr goi_table_laser_ref 0 300"),    # 301 temperatures: "Temperature range is too big"
    ("ltr_rev",    "ocalltr goi_table_laser_ref 300 0"),
    ("cdvs_bad",   "ocalcdvs 2026-1-01T12:00 1.2"),        # both format complaints, then the image read
    ("cfgs_bad",   "ocalcfgs bad-name.x 1"),               # a name uci cannot look up: ":1863 UCI option lookup FAILED"
    ("cfgs_nodot", "ocalcfgs nodot 5"),                    # no option part: a section `config 5 'nodot'`
    ("cfgs_nodot_badtype", "ocalcfgs nodot2 bad-type"),    # ... with a type uci may refuse
    ("cfgs",       "ocalcfgs measurement.V0K_Tref 9999"),  # LAST: WRITES goi_config (libuci export re-serialise)
]

# a few cases MUST record an ioctl (the setters/getters/actions); the rest (help/-h/reject/unknown) issue none.
_WITH_IOCTL = {"bls", "bms", "tgs", "las", "mccs", "mgs", "dae", "dad", "odi", "tg", "bg", "blg", "bmg", "tgg", "lag",
               "mccs_pl3", "mgs_pl3", "adg_frac",
               "brs", "brs0", "de", "de0", "cr", "mccg0", "mccg3", "mgg2", "mgg3", "mlg", "mlg0",
               "bs7", "bs1", "bs0", "mtg3", "mts3", "mgrs3", "clg",
               # FLOAT tier (W793 finish): these issue device ioctls; clkg/cs issue none.
               "racg", "acg", "alg", "aisg", "grg", "lcg", "mof", "mgf", "tlg", "cfrg", "lcs", "adg", "abg", "lg", "ltg",
               "mcg", "trg"}

# OURS-vs-vendor cases whose ACK axis is NOT compared because the vendor leaks UNINITIALISED STACK into the reply
# (measured: the field is independent of every fixture and varies only with the command-sequence position, so a
# different binary cannot reproduce it). The ioctl stream and files ARE still compared. (mcg left this set in W845: its
# engine writes all ten outputs on success, and on a failure they are compared as "ours 0, vendor anything" —
# _ERR_UNINIT["mcg"].)
_ACK_SKIP = {"lter", "vter"}


def drive_all(dmn):
    axes = {}
    for name, cmd in OCAL_CASES:
        axes[name] = dmn.drive(cmd)
    final = dmn.stop()
    return axes, final


def control_determinism(a, build, workroot):
    print("== ocal determinism (vendor vs vendor: ioctl stream, ack, files identical per verb)")
    d1 = Daemon(place_vendor(a, build, workroot, "ocal_det1"), "ocal")
    ax1, f1 = drive_all(d1)
    d2 = Daemon(place_vendor(a, build, workroot, "ocal_det2"), "ocal")
    ax2, f2 = drive_all(d2)
    for name, _ in OCAL_CASES:
        if name in _WITH_IOCTL and not ax1[name]["ioctl"]:
            broken("ocal+shim recorded no ioctl for %r (shim injection failed?)" % name)
        ok = (ax1[name]["ioctl"] == ax2[name]["ioctl"] and ax1[name]["ack"] == ax2[name]["ack"]
              and ax1[name]["files"] == ax2[name]["files"] and ax1[name]["stdout"] == ax2[name]["stdout"]
              and ax1[name]["stderr"] == ax2[name]["stderr"])
        if not ok:
            print("     det.%s v1=%r v2=%r" % (name, ax1[name], ax2[name]))
        check("ocal.determinism.%s" % name, ok)
    check("ocal.determinism.exit", f1["rc"] == f2["rc"])


def control_ours(a, build, workroot, our):
    print("== ocal OURS vs vendor (the musl daemon behaves like the shipped ELF, per verb, every axis)")
    dv = Daemon(place_vendor(a, build, workroot, "ocal_v"), "ocal")
    axv, fv = drive_all(dv)
    do = Daemon(place_ours(a, build, workroot, "ocal_o", our), "ocal")
    axo, fo = drive_all(do)
    for name, _ in OCAL_CASES:
        if name in _WITH_IOCTL:
            if not check("ocal.ours.%s.records_ioctl" % name, bool(axo[name]["ioctl"]),
                         "ours recorded no ioctl"):
                continue
        ok_ioctl = axv[name]["ioctl"] == axo[name]["ioctl"]
        # float-aware: %f fields ULP-tolerant, rest exact; _ACK_SKIP verbs leak uninitialised stack (§G) so their
        # ack is not comparable across binaries — the ioctl stream + files still are.
        va, oa = axv[name]["ack"], axo[name]["ack"]
        if name in _ERR_UNINIT and (va.startswith(b"errorcode=-") or oa.startswith(b"errorcode=-")):
            va, oa = _mask_uninit(va, _ERR_UNINIT[name], False), _mask_uninit(oa, _ERR_UNINIT[name], True)
        ok_ack = (name in _ACK_SKIP) or ack_equal(va, oa)
        ok_files = axv[name]["files"] == axo[name]["files"]
        ok_out = axv[name]["stdout"] == axo[name]["stdout"]          # W843: the debug printer, byte for byte
        ok_err = axv[name]["stderr"] == axo[name]["stderr"]          # W845: the goi engine's stderr printer
        if not (ok_ioctl and ok_ack and ok_files and ok_out and ok_err):
            print("     ours.%s:" % name)
            if not ok_ioctl: print("        ioctl v=%r o=%r" % (axv[name]["ioctl"], axo[name]["ioctl"]))
            if not ok_ack:   print("        ack   v=%r o=%r" % (axv[name]["ack"], axo[name]["ack"]))
            if not ok_files: print("        files v=%r o=%r" % (axv[name]["files"], axo[name]["files"]))
            if not ok_out:   print("        stdout v=%r o=%r" % (axv[name]["stdout"], axo[name]["stdout"]))
            if not ok_err:   print("        stderr v=%r o=%r" % (axv[name]["stderr"], axo[name]["stderr"]))
        check("ocal.ours.%s" % name, ok_ioctl and ok_ack and ok_files and ok_out and ok_err,
              "OUR ocal daemon diverges from the vendor on %r" % name)
    check("ocal.ours.exit", fv["rc"] == fo["rc"] and fv["stderr"] == fo["stderr"],
          "exit rc / stderr differs: v=%r %r o=%r %r" % (fv["rc"], fv["stderr"], fo["rc"], fo["stderr"]))


def control_mutant(a, build, workroot, mut):
    print("== ocal MUTANT: the suite MUST catch (1) ocalbg wrong struct offset and (2) ocalracg mis-scaled %f")
    dv = Daemon(place_vendor(a, build, workroot, "ocal_mut_v"), "ocal")
    avb = dv.drive("ocalbg")
    avr = dv.drive("ocalracg")
    dv.stop()
    dm = Daemon(place_ours(a, build, workroot, "ocal_mut_m", mut), "ocal")
    amb = dm.drive("ocalbg")
    amr = dm.drive("ocalracg")
    dm.stop()
    # (1) the int-offset mutant (ocal_bert_get): the raw ack bytes must differ.
    diverged_bg = (avb["ack"] != amb["ack"])
    if not diverged_bg:
        print("     mutant bg ack v=%r m=%r" % (avb["ack"], amb["ack"]))
    check("ocal.mutant.caught", diverged_bg,
          "the bert_get offset mutant did NOT diverge from the vendor -> the suite would not bite")
    # (2) the %f MIS-SCALE mutant (ocalracg 1/16384 -> 1/8192): the FLOAT-AWARE comparator must REJECT it (a 2x
    #     error is far outside the last-ULP tolerance), proving ack_equal is not masking real float divergence.
    diverged_racg = not ack_equal(avr["ack"], amr["ack"])
    if not diverged_racg:
        print("     mutant racg ack v=%r m=%r" % (avr["ack"], amr["ack"]))
    check("ocal.mutant.racg_misscale", diverged_racg,
          "the av_curr mis-scale mutant was NOT rejected by the float comparator -> the tolerance is masking bugs")


# W835: ocalclg's 5-sample float average (engine @0x40a3e4) on samples that DIFFER — the per-request reply sequence
# fix/ior/c00cd029.seq (fakedev.c / ocal_sim.c): one fresh daemon pair per scenario, so its one clg reads replies 0..4.
# Each scenario: five (p0, p1) s16 sample pairs. The plain fixture's identical samples cannot tell a mean from a copy.
CLG_SEQ_CASES = [
    ("mean_trunc",   [(100, -3), (101, -3), (103, -2), (100, -2), (102, -2)]),      # 101.2 -> 101; -2.4 + 0.5 -> -1
    ("mean_up",      [(5, 7), (5, 7), (5, 7), (5, 7), (8, 9)]),                     # 5.6 -> 6; 7.4 -> 7
    ("outlier_mid",  [(10, -32700), (32700, 5), (20, 5), (30, 5), (40, 5)]),        # the out-of-range sample wins
    ("outlier_last", [(32700, 1), (1, 2), (-32768, 3), (2, 4), (3, 32767)]),        # the LAST out-of-range one wins
    ("edges",        [(32699, -32699)] * 5),                                         # the range edges are in range
    ("big_sum",      [(32699, -32699), (32698, -32698), (32697, -32697), (32699, -32699), (32698, -32698)]),
]


def control_clg_seq(a, build, workroot, our):
    print("== ocal ocalclg: the 5-sample float average on differing samples (ours vs vendor)")
    import struct as _st
    for name, samples in CLG_SEQ_CASES:
        blob = b"".join(_st.pack(">hh", p0, p1) + bytes(8) for p0, p1 in samples)
        acks = []
        for side, tag in (("vendor", "clg_v_" + name), ("ours", "clg_o_" + name)):
            t = place_vendor(a, build, workroot, tag) if side == "vendor" else place_ours(a, build, workroot, tag, our)
            open(t.p("fix/ior/c00cd029.seq"), "wb").write(blob)
            d = Daemon(t, "ocal")
            ax = d.drive("ocalclg 2 0")
            d.stop()
            acks.append(ax)
        v, o = acks
        n_reads = v["ioctl"].count("req=0xc00cd029")
        check("ocal.clg_seq.%s.vendor_reads5" % name, n_reads == 5, "the vendor issued %d level reads" % n_reads)
        check("ocal.clg_seq.%s.ioctl" % name, v["ioctl"] == o["ioctl"], "ioctl v=%r o=%r" % (v["ioctl"], o["ioctl"]))
        check("ocal.clg_seq.%s.ack" % name, v["ack"] == o["ack"], "ack v=%r o=%r" % (v["ack"], o["ack"]))
        print("     %-13s vendor %s" % (name, v["ack"].decode("latin1").strip()))


# ---- W843: the ERROR paths, where the vendor's gated debug printer speaks ("OCAL ERR: ..." on stdout, printf +
# vprintf, @0x40abf8 MSG / @0x40ac28 WRN / @0x40ac5c ERR). Every verb that issues an ioctl is re-driven once per DISTINCT
# request it issued in the plain run (read from the VENDOR's own ioctl stream), with that request's x.error forced
# (fix/force/<req>), and the two daemons must agree on the ioctl stream, the ack and the stdout. The plain run's
# fixtures stay in place, so every other request still succeeds: this is "the k-th distinct call fails" for each k.
FORCE_ERR = "-5"            # neither 0 nor the -1/-3 the engines return themselves: a propagated code is visible
_REQ_RE = re.compile(r"req=0x([0-9a-f]+)")


def _force_reqs(ioctl_text):
    seen = []
    for m in _REQ_RE.finditer(ioctl_text):
        if m.group(1) not in seen:
            seen.append(m.group(1))
    return seen


_MCG_FIELDS = ("ith", "se", "curvature", "ibias_min", "ibias_max", "imod_min", "imod_max", "i_max", "zero_p0", "zero_p1")

# A getter whose ioctl FAILS leaves its value fields unwritten in the vendor, so its reply shows the wrapper's stale
# stack there (DATA: e.g. tg @0x4095c2 branches to the -1 return before the stores @0x4095d4; bg @0x409904, blg @0x4099c4,
# bmg @0x409968, tgg @0x4096d2, lag @0x40974e, cr @0x4067e4, mccg @0x407486/0x40749e, mgg @0x40a6da/0x40a6f2). Ours
# reports 0 there (§G, ocal error path uninit fields): on the error paths these fields are compared as "ours 0, vendor
# anything", everything else in the reply byte for byte.
_ERR_UNINIT = {"tg": ("temperature",), "bg": ("bert_state",), "blg": ("loop_mode",), "bmg": ("bert_mode",),
               "tgg": ("gvs",), "lag": ("seconds",), "cr": ("ready",),
               "mccg0": ("cal_current", "quality"), "mccg3": ("cal_current", "quality"),
               "mgg2": ("tia_gain_selector", "quality"), "mgg3": ("tia_gain_selector", "quality"),
               # W845: the characterisation (@0x408118) writes its ten outputs only on success
               "mcg": _MCG_FIELDS}


def _mask_uninit(ack, fields, ours):
    """replace each field's value by '*'; for OUR side the value must be 0 (or 0.000000, a %f field) — else it stays and
    the compare fails."""
    for f in fields:
        pat = re.compile(rb"(\b" + f.encode() + rb"=)(\S+)")
        ack = pat.sub(lambda m: m.group(1) + (b"*" if (not ours or m.group(2) in (b"0", b"0.000000")) else m.group(2)),
                      ack)
    return ack


def _cmp_axes(tag, v, o, ack_skip=False, uninit=()):
    ok_ioctl = v["ioctl"] == o["ioctl"]
    if uninit and (v["ack"].startswith(b"errorcode=-") or o["ack"].startswith(b"errorcode=-")):
        v = dict(v, ack=_mask_uninit(v["ack"], uninit, False))
        o = dict(o, ack=_mask_uninit(o["ack"], uninit, True))
    ok_ack = ack_skip or ack_equal(v["ack"], o["ack"])
    ok_files = v["files"] == o["files"]
    ok_out = v["stdout"] == o["stdout"]
    ok_err = v["stderr"] == o["stderr"]
    if not (ok_ioctl and ok_ack and ok_files and ok_out and ok_err):
        print("     %s:" % tag)
        if not ok_ioctl: print("        ioctl v=%r o=%r" % (v["ioctl"], o["ioctl"]))
        if not ok_ack:   print("        ack   v=%r o=%r" % (v["ack"], o["ack"]))
        if not ok_files: print("        files v=%r o=%r" % (v["files"], o["files"]))
        if not ok_out:   print("        stdout v=%r o=%r" % (v["stdout"], o["stdout"]))
        if not ok_err:   print("        stderr v=%r o=%r" % (v["stderr"], o["stderr"]))
    return check(tag, ok_ioctl and ok_ack and ok_files and ok_out and ok_err, "ours diverges from the vendor")


def _drive_forced(dmn, cmd, force):
    """drive `cmd` with fix/force/<req> = value for each (req, value) in `force`, then remove the files."""
    paths = []
    for rq, val in force.items():
        fp = dmn.t.p("fix/force/" + rq)
        os.makedirs(os.path.dirname(fp), exist_ok=True)
        open(fp, "w").write(val)
        paths.append(fp)
    try:
        return dmn.drive(cmd)
    finally:
        for fp in paths:
            os.unlink(fp)


def control_force(a, build, workroot, our):
    print("== ocal ERROR paths: each verb with each of its requests failing (x.error %s) — ioctl, ack, stdout" % FORCE_ERR)
    dv = Daemon(place_vendor(a, build, workroot, "ocal_fv"), "ocal")
    do = Daemon(place_ours(a, build, workroot, "ocal_fo", our), "ocal")
    n = printed = 0
    for name, cmd in OCAL_CASES:
        if name not in _WITH_IOCTL:
            continue
        base = dv.drive(cmd)
        do.drive(cmd)                       # keep the two daemons' files in step
        for rq in _force_reqs(base["ioctl"]):
            v = _drive_forced(dv, cmd, {rq: FORCE_ERR})
            o = _drive_forced(do, cmd, {rq: FORCE_ERR})
            n += 1
            printed += bool(v["stdout"])
            _cmp_axes("ocal.force.%s.%s" % (name, rq), v, o, ack_skip=name in _ACK_SKIP,
                      uninit=_ERR_UNINIT.get(name, ()))
    fv, fo = dv.stop(), do.stop()
    print("     %d forced runs, %d of them made the vendor print" % (n, printed))
    if not printed:
        broken("no forced error made the vendor print: the stdout capture is not measuring")
    check("ocal.force.exit", fv["rc"] == fo["rc"], "exit rc differs: v=%r o=%r" % (fv["rc"], fo["rc"]))


# "a forced error on call N only": fix/force/<req> = "<err>@<N>" fails only the N-th call (0-based, per request, counted
# from the daemon's start or the last fix/epoch change — _case_run bumps it). (name, cmd, {req: value}).
FORCE_AT_CASES = [
    ("clg_read2",   "ocalclg 2 0",       {"c00cd029": "-5@2"}),          # the 3rd of the 5 level reads fails
    ("clg_read4",   "ocalclg 2 0",       {"c00cd029": "-5@4"}),          # the last one
    ("adg_adc7",    "ocaladg 20 0.001",  {"4002d02d": "-5@7"}),          # an ADC read inside the settle loop
    ("abg_adc0",    "ocalabg 0.001 20 0.1 40", {"4002d02d": "-5@0"}),
    ("lg_poll3",    "ocallg 1.0 2.0 0 0", {"4004cf0b": "-5@3"}),         # a loop-mode poll mid-measurement
    ("lcg_mod",     "ocallcg",           {"4002d013": "-5@0"}),
    ("tgs_wrn",     "ocaltgs 42",        {"2000d026": "4313"}),          # the offset find's 4313 -> the WRN line
]


def control_force_at(a, build, workroot, our):
    print("== ocal ERROR on ONE call (fix/force <err>@<N>, the counters restarted per case by fix/epoch)")
    dv = Daemon(place_vendor(a, build, workroot, "ocal_fa_v"), "ocal")
    do = Daemon(place_ours(a, build, workroot, "ocal_fa_o", our), "ocal")
    for name, cmd, force in FORCE_AT_CASES:
        _cmp_axes("ocal.force_at.%s" % name, _case_run(dv, {}, [], cmd, force), _case_run(do, {}, [], cmd, force))
    dv.stop(); do.stop()


# The level gate (vendor .data @0x42a70c, default 1; ocaldls stores any value < 3, signed). MSG prints iff level == 0,
# WRN iff (unsigned)level < 2, ERR iff (unsigned)level < 3 — so a NEGATIVE level silences all three. Each step: set the
# level, then a verb whose forced error prints at WRN (tgs, 4313 from the offset find) and one at ERR (tg).
LEVEL_STEPS = ["0", "1", "2", "-1", "3", "1"]


def control_levels(a, build, workroot, our):
    print("== ocal debug-level gate: MSG/WRN/ERR per level (ocaldls), ours vs vendor")
    dv = Daemon(place_vendor(a, build, workroot, "ocal_lv"), "ocal")
    do = Daemon(place_ours(a, build, workroot, "ocal_lo", our), "ocal")
    for lv in LEVEL_STEPS:
        for tag, cmd, force in (("dls", "ocaldls " + lv, {}), ("dlg", "ocaldlg", {}),
                                ("wrn", "ocaltgs 42", {"2000d026": "4313"}),
                                ("err", "ocaltg", {"4002cb03": FORCE_ERR})):
            v = _drive_forced(dv, cmd, force)
            o = _drive_forced(do, cmd, force)
            _cmp_axes("ocal.level.%s.%s" % (lv, tag), v, o, uninit=_ERR_UNINIT["tg"] if tag == "err" else ())
    dv.stop(); do.stop()


def control_print_mutants(a, build, workroot, muts):
    """the printer mutants MUST diverge on the stdout axis: (gate) the ERR test made signed, (text) one site's text."""
    print("== ocal printer MUTANTS: the stdout axis must catch them")
    steps = [("ocaldls -1", {}), ("ocaltg", {"4002cb03": FORCE_ERR}), ("ocaldls 1", {}),
             ("ocalbls 1", {"8004cf0a": FORCE_ERR})]
    dv = Daemon(place_vendor(a, build, workroot, "ocal_pm_v"), "ocal")
    av = [_drive_forced(dv, c, f)["stdout"] for c, f in steps]
    dv.stop()
    for mname, mpath in muts:
        dm = Daemon(place_ours(a, build, workroot, "ocal_pm_" + mname, mpath), "ocal")
        am = [_drive_forced(dm, c, f)["stdout"] for c, f in steps]
        dm.stop()
        check("ocal.print_mutant.%s.caught" % mname, am != av,
              "the %s printer mutant printed what the vendor prints -> the stdout axis would not bite" % mname)


# ---- W843: paths only a different fixture reaches — each "from the start" (_case_run: fix/epoch restarts the counters).
# (name, [pre-commands], command, {fixture file under fix/: bytes}, sweep). sweep=True re-runs the case once per distinct
# request the vendor issued, that request forced to fail (fresh daemons each), so every step of the path fails once.
def _be16s(vals):
    import struct as _st
    return b"".join(_st.pack(">H", v & 0xffff) for v in vals)


def _rssi(vals):                       # c005d02f: 5-byte replies, the raw current in BE16 @0
    import struct as _st
    return b"".join(_st.pack(">H", v) + bytes(3) for v in vals)


# apd_break_get's search (engine @0x406924) needs the ADC to read back each DAC it writes (a settle converges when
# |adc - dac| < dac/100) and a chosen RSSI current per point. The DAC sequences are the search's own (worked out from
# the decode for these currents; if they were wrong the settle would fail and the vendor's errorcode would say so —
# the coverage checks below require the search's own outcome code).
_ABG = "ocalabg 0.001 20 0.1 40"       # iA = 16, dac(min) = 10240, dac(max) = 20480
FIXTURE_CASES = [
    # the full search: coarse 10164 / 11132 / 12100, back-off 11616, fine 11374 / 11132 / 11253 -> 11193 / 512
    ("abg_search", ["ocaldls 0"], _ABG,
     {"ior/4002d02d.seq": _be16s([10240, 10164, 11132, 12100, 11616, 11374, 11132, 11253]),
      "ior/c005d02f.seq": _rssi([10, 12, 14, 30, 20, 18, 10, 17])}, False),
    ("abg_search_lv1", [], _ABG,      # the same at the default level: the MSG lines are gated off
     {"ior/4002d02d.seq": _be16s([10240, 10164, 11132, 12100, 11616, 11374, 11132, 11253]),
      "ior/c005d02f.seq": _rssi([10, 12, 14, 30, 20, 18, 10, 17])}, False),
    ("abg_min_high", ["ocaldls 0"], _ABG,                                  # first current above the limit -> -7
     {"ior/4002d02d.seq": _be16s([10240]), "ior/c005d02f.seq": _rssi([30])}, False),
    ("abg_max_low", ["ocaldls 0"], "ocalabg 0.001 20 0.1 20.5",          # no crossing below dac(max) -> -6
     {"ior/4002d02d.seq": _be16s([10240, 10164, 10648]), "ior/c005d02f.seq": _rssi([10, 12, 12])}, False),
    ("abg_unexpected", ["ocaldls 0"], "ocalabg 0.001 20 0.1 21",         # a midpoint on neither side -> -5
     {"ior/4002d02d.seq": _be16s([10240, 10164, 10648, 10406]), "ior/c005d02f.seq": _rssi([10, 12, 30, 12])}, True),
    ("adg_conv", [], "ocaladg 1.3 0.001",                                  # converges: the dark current is read
     {"ior/4002d02d.seq": _be16s([665])}, True),
    ("lcs_mode0", [], "ocallcs 1.5 2.25", {"ior/4004cf0b.bin": bytes(4)}, True),      # loop mode 0: both currents set
    ("lcs_neg", [], "ocallcs -1.0 2.0", {"ior/4004cf0b.bin": bytes([0, 0, 0, 1])}, False),  # a negative one is skipped
    ("lg_loop1", [], "ocallg 1.5 2.0 3 7", {"ior/4004cf0b.bin": bytes([0, 0, 0, 1])}, True),  # no loop switch
    ("lg_negcur", [], "ocallg -1.5 2.0 3 7", {"ior/4004cf0b.bin": bytes([0, 0, 0, 1])}, False),  # W845: -1.5 mA -> 0x0000
    ("adg_negv", [], "ocaladg -1.3 0.001", {}, False),                     # W845: a negative voltage's DAC word is 0
    ("lg_switch", [], "ocallg 1.5 2.0 3 7",                                # 0 -> set 1 -> reads 1 -> ... -> back to 0
     {"ior/4004cf0b.seq": bytes(4) + bytes([0, 0, 0, 1])}, True),
    # (NOT here: mcg with the loop already closed — the characterisation behind it is not ported, §G ocal mpd measure)
    ("cfrg_dbg", [], "ocalcfrg",                                           # debug mode: the DBG ratios 0x4006d039
     {"ior/4004d004.bin": bytes([0, 0, 0, 1]), "ior/4006d039.bin": bytes([1, 2, 3, 4, 5, 6])}, True),
    ("cfgg_hit", [], "ocalcfgg monitor.MPD_Calibration_PL0",               # a cfg_get that finds its option
     {"../etc/config/goi_defaults": b"config goi 'monitor'\n\toption MPD_Calibration_PL0 '3'\n"}, False),
    ("trg_p0", [], "ocaltrg 100", {"ior/4002cb03.bin": bytes(2)}, False),             # P = 0: the vendor's inf
    ("mgf_pl3", [], "ocalmgf 0",                                           # goi_defaults says PL0 mode 3
     {"../etc/config/goi_defaults": b"config goi 'monitor'\n\toption MPD_Calibration_PL0 '3'\n"}, True),
    ("mgf_badval", [], "ocalmgf 0",                                        # an unparseable value
     {"../etc/config/goi_defaults": b"config goi 'monitor'\n\toption MPD_Calibration_PL0 'x'\n"}, False),
    ("csg_val", [], "ocalcsg", {}, False),
]
# the outcome each search case must reach on the VENDOR (else the fixture did not drive the path it is named for)
_FIXTURE_EXPECT = {"abg_search": b"errorcode=0 ", "abg_min_high": b"errorcode=-7 ", "abg_max_low": b"errorcode=-6 ",
                   "abg_unexpected": b"errorcode=-5 ", "adg_conv": b"errorcode=0 ", "lcs_mode0": b"errorcode=0 ",
                   "lg_loop1": b"errorcode=0 ", "lg_switch": b"errorcode=0 ", "cfrg_dbg": b"errorcode=0 "}


_epoch_n = [0]


def _seq_guard(rel, blob):
    """fakedev.c reads at most 4,096 B of a fix/ior/*.seq and OUR side's fakedev_reply.h refuses a file over 4,095 B (then
    answers from .bin): the two sides would answer differently, so a larger .seq is a BROKEN PROBE, never a case"""
    if rel.endswith(".seq") and len(blob) > 4095:
        broken("fixture %s is %d B: a .seq must stay under 4,096 B (fakedev / fakedev_reply.h read limits)" % (rel, len(blob)))


def _case_run(d, files, pre, cmd, force=None):
    """one case in a long-lived daemon `d`, "from the start": the fixture files written (any file they replace kept and
    put back after), fix/epoch bumped (fakedev.c / fakedev_reply.h restart their per-request .seq and @N counters),
    the debug level back at the vendor default, the pre-commands, then `cmd` with `force` — returns cmd's axes."""
    saved = {}
    for rel, blob in files.items():
        _seq_guard(rel, blob)
        fp = os.path.normpath(d.t.p("fix/" + rel))
        saved[fp] = open(fp, "rb").read() if os.path.exists(fp) else None
        os.makedirs(os.path.dirname(fp), exist_ok=True)
        open(fp, "wb").write(blob)
    _epoch_n[0] += 1
    open(d.t.p("fix/epoch"), "w").write(str(_epoch_n[0]))
    try:
        d.drive("ocaldls 1")
        for c in pre:
            d.drive(c)
        return _drive_forced(d, cmd, force or {})
    finally:
        for fp, old in saved.items():
            if old is None:
                os.unlink(fp)
            else:
                open(fp, "wb").write(old)


def control_fixture_cases(a, build, workroot, our):
    print("== ocal fixture-reached paths: searches, loop-mode arms, debug-mode ratios, + their error sweeps")
    dv = Daemon(place_vendor(a, build, workroot, "ocal_fx_v"), "ocal")
    do = Daemon(place_ours(a, build, workroot, "ocal_fx_o", our), "ocal")
    for name, pre, cmd, files, sweep in FIXTURE_CASES:
        v = _case_run(dv, files, pre, cmd)
        o = _case_run(do, files, pre, cmd)
        if name in _FIXTURE_EXPECT and not v["ack"].startswith(_FIXTURE_EXPECT[name]):
            broken("fixture case %s did not reach its path on the vendor: ack %r" % (name, v["ack"]))
        _cmp_axes("ocal.fixture.%s" % name, v, o)
        print("     %-15s vendor %s" % (name, v["ack"].decode("latin1").strip()[:110]))
        if not sweep:
            continue
        for rq in _force_reqs(v["ioctl"]):
            fv = _case_run(dv, files, pre, cmd, {rq: FORCE_ERR})
            fo = _case_run(do, files, pre, cmd, {rq: FORCE_ERR})
            _cmp_axes("ocal.fixture.%s.force.%s" % (name, rq), fv, fo)
    fv, fo = dv.stop(), do.stop()
    check("ocal.fixture.exit", fv["rc"] == fo["rc"], "exit rc differs: v=%r o=%r" % (fv["rc"], fo["rc"]))


# ---- W845: the MPD characterisation (ocalmcg / ocalltg, engine @0x408118 + its fit @0x4028c0) on a FAKE LASER. Every
# read the engine makes is answered from per-request .seq fixtures that _ocal_mcg.py's model of the engine produced by
# driving a laser (level = zero + k·(I - ith) - q·(I - ith)², or a case's own function). The model is only the fixture
# generator: each case first requires the VENDOR to reach the outcome the model predicted (BROKEN PROBE otherwise), then
# compares ours with the vendor on every axis. (name, verb, laser kwargs, (zero_meas, step_coarse, step_fine, current_max),
# loop-mode fixture, goi_defaults text, sweep). sweep: every request the vendor issued fails once at call 0, 1, the middle,
# the last but one and the last (fresh counters each) — every step of the sweeps, the fits' inputs and the restore.
import _ocal_mcg
_MCG_RANGES = b"config goi 'ranges'\n\toption Ibias_Max '40'\n\toption Imod_Max '40'\n\toption IbiasImod_Max '70'\n"
_MCG_P = (10, 2.0, 0.5, 60.0)
_LOOP1 = {"ior/4004cf0b.bin": bytes([0, 0, 0, 1])}
_LOOP2 = {"ior/4004cf0b.seq": bytes([0, 0, 0, 2, 0, 0, 0, 1])}       # found 2: closed, polled to 1, put back at the end
_LOOP0 = {"ior/4004cf0b.seq": bytes([0, 0, 0, 0, 0, 0, 0, 1])}       # found 0: closed and LEFT closed (the vendor's rule)


def _lvl(f, z):
    return lambda i: int(z + f(i))


def _mcg_line(f):                    # a level function for both channels (P0: zero 50, P1: zero 60)
    return dict(p0=_lvl(f, 50), p1=_lvl(f, 60))


MCG_CASES = [
    ("lin",         "mcg", dict(),        _MCG_P, _LOOP1, _MCG_RANGES, True),    # linear fit branch: x0 = -c/b
    ("curv",        "mcg", dict(q=0.4),   _MCG_P, _LOOP1, _MCG_RANGES, False),   # curved: x0 from the root, se = sqrt
    ("curv_switch", "mcg", dict(q=0.4),   _MCG_P, _LOOP2, _MCG_RANGES, True),
    ("open0",       "mcg", dict(),        _MCG_P, _LOOP0, _MCG_RANGES, False),
    ("ltg_lin",     "ltg", dict(),        _MCG_P, _LOOP1, _MCG_RANGES, False),
    ("ltg_curv",    "ltg", dict(q=0.4),   _MCG_P, _LOOP2, _MCG_RANGES, True),
    ("zmeas1",      "mcg", dict(),        (1, 2.0, 0.5, 60.0), _LOOP1, _MCG_RANGES, False),   # WRN, then 2
    ("mod_neg",     "mcg", dict(rb=lambda cw: cw + 0x0400), _MCG_P, _LOOP1, _MCG_RANGES, False),  # I - bias < 0: 0x0000
    ("p1_high",     "mcg", dict(p1=lambda i: 32700 if i > 40 else int(60 + 80 * (i - 10))),
     _MCG_P, _LOOP1, _MCG_RANGES, False),                                        # "Current too high" ends the sweep
    # refusals
    ("p0_high",     "mcg", dict(p0=lambda i: 32700 if i > 13 else int(50 + max(0, 80 * (i - 10)))),
     _MCG_P, _LOOP1, _MCG_RANGES, False),                                        # too high, then fit 1: too few points
    ("flat",        "mcg", dict(k=0.0),   _MCG_P, _LOOP1, _MCG_RANGES, False),   # no significant increase
    ("fit_grad",    "mcg", dict(p0=lambda i: 2000 if i > 11 else 50, p1=lambda i: int(3000 - 50 * i)),
     _MCG_P, _LOOP1, _MCG_RANGES, False),
    ("fit_zero",    "mcg", dict(p0=lambda i: int(50 + 80 * i) if i > 11 else 50, p1=lambda i: int(60 + 80 * i + 600)),
     _MCG_P, _LOOP1, _MCG_RANGES, False),
    ("fit_cross",   "mcg", dict(p1=lambda i: int(60 - (i - 35) ** 2 - 10)), _MCG_P, _LOOP1, _MCG_RANGES, False),
    ("line_few",    "mcg", dict(noise=(-300, 250, 300, -280, 0, 290, -310, 100, 0, -10)), _MCG_P, _LOOP1, _MCG_RANGES,
     False),
    ("line_grad",   "mcg", _mcg_line(lambda i: 0 if i <= 10 else (80 * (i - 10) if i >= 14.5 else 300 - 60 * (i - 10))),
     _MCG_P, _LOOP1, _MCG_RANGES, False),
    ("line_zero",   "mcg", _mcg_line(lambda i: 0 if i <= 10 else (80 * (i - 10) if i >= 14.5 else 100 + 5 * (i - 10))),
     _MCG_P, _LOOP1, _MCG_RANGES, False),
    ("nomem",       "mcg", dict(),        (10, 0.0, 0.5, 60.0), _LOOP1, _MCG_RANGES, False),  # step 0: n = INT_MAX
    ("nomem_new",   "mcg", dict(),        (10, 2.0, 0.0, 60.0), _LOOP1, _MCG_RANGES, False),  # fine step 0
    ("n0",          "mcg", dict(),        (10, 2.0, 0.5, 1.5), _LOOP1, _MCG_RANGES, False),   # no point: malloc(0)
    ("nneg",        "mcg", dict(),        (10, -2.0, 0.5, 60.0), _LOOP1, _MCG_RANGES, False),
    ("no_ibmax",    "mcg", dict(),        _MCG_P, _LOOP1, b"config goi 'ranges'\n\toption Imod_Max '40'\n", False),
    ("no_immax",    "mcg", dict(),        _MCG_P, _LOOP1, b"config goi 'ranges'\n\toption Ibias_Max '40'\n", False),
    ("no_ibimmax",  "mcg", dict(),        _MCG_P, _LOOP1,
     b"config goi 'ranges'\n\toption Ibias_Max '40'\n\toption Imod_Max '40'\n", False),
    # #FAITHFUL-FIX(ocal mcg level-not-found code): the vendor prints the ERR line and returns 0 with its outputs unwritten
    ("zero_p0",     "mcg", dict(zero=lambda k: (32767 if k == 3 else 50, 60)), _MCG_P, _LOOP1, _MCG_RANGES, False),
    ("zero_p1",     "mcg", dict(zero=lambda k: (50, -32700 if k == 5 else 60)), _MCG_P, _LOOP1, _MCG_RANGES, False),
    ("p0_none",     "mcg", dict(p0=lambda i: -32768 if 5.5 < i < 6.5 else 50), _MCG_P, _LOOP1, _MCG_RANGES, False),
    ("p1_none",     "mcg", dict(p1=lambda i: -32700 if i > 30 else int(60 + 80 * (i - 10))), _MCG_P, _LOOP1,
     _MCG_RANGES, False),
    ("ltg_p1_none", "ltg", dict(p1=lambda i: -32700 if i > 30 else int(60 + 80 * (i - 10))), _MCG_P, _LOOP1,
     _MCG_RANGES, False),
]


def _mcg_case(name, verb, kw, p, loop, ranges):
    import struct as _st
    L = _ocal_mcg.Laser(**kw)
    zmeas, csc, csf, cmax = p
    if verb == "ltg":
        zmeas = 10                               # ocal_laser_thr_get's own (DATA @0x409512)
    rng = tuple(v if (b"option %s " % k) in ranges else None          # the three limits _MCG_RANGES gives
                for v, k in zip((40.0, 40.0, 70.0), (b"Ibias_Max", b"Imod_Max", b"IbiasImod_Max")))
    pred = _ocal_mcg.run(L, zmeas, csc, csf, cmax, ranges=rng)
    files = L.seq_files()
    files.update(loop)
    files["ior/4008c911.bin"] = bytes(4) + _st.pack(">HH", 512, 256)       # ibias_min 2.0, imod_min 1.0
    files["../etc/config/goi_defaults"] = ranges
    cmd = ("ocalmcg %d %s %s %s 3" % (zmeas, csc, csf, cmax)) if verb == "mcg" else ("ocalltg %s %s %s" % (csc, csf, cmax))
    return files, cmd, pred, L


def _mcg_flushed(d, files, cmd):
    """one MCG case, then a verb whose ERR line ends with a newline: three of the engine's texts have none ("…Zero level
    (P0|P1) not found!", ":3562 MPD level search failed"), so both C libraries keep them in the line-buffered stdout until
    the next newline — the flush verb's stdout (the held text first) belongs to the case."""
    ax = _case_run(d, files, ["ocaldls 0"], cmd)
    fl = _drive_forced(d, "ocaltg", {"4002cb03": FORCE_ERR})
    return dict(ax, stdout=ax["stdout"] + fl["stdout"], stderr=ax["stderr"] + fl["stderr"], case_stdout=ax["stdout"],
                flush_stdout=fl["stdout"])


def _mcg_expect(name, verb, pred, v):
    """the vendor must reach the model's outcome, else the fixture missed its path (BROKEN PROBE)."""
    kind, what = pred[0], pred[1]
    if kind == "ok" and verb == "mcg":
        good = ack_equal(v["ack"], _ocal_mcg.reply(what))
    elif kind == "ok":
        good = ack_equal(b" ".join(v["ack"].split(b" ")[:2]), b"errorcode=0 laser_thr_current=%f" % what["ith"])
    elif kind == "fix":
        good = v["ack"].startswith(b"errorcode=0 ") and what.encode() in v["stdout"]
    else:
        good = v["ack"].startswith(b"errorcode=-1 ") and what.encode() in v["stdout"]
    if not good:
        broken("mcg case %s: the vendor did not reach the model's %s (%r): ack %r stdout %r"
               % (name, kind, what, v["ack"][:160], v["stdout"][-200:]))


def _mcg_fix_ack(v, o, verb):
    """#FAITHFUL-FIX(ocal mcg level-not-found code): the vendor answers errorcode=0 with its outputs unwritten (stack);
    ours -1 with the outputs 0 (mcg) / laser_thr_current 0 and ocal_laser_thr_get's refusal line (ltg) — every other
    axis must still equal."""
    fields = _MCG_FIELDS if verb == "mcg" else ("laser_thr_current",)
    va = _mask_uninit(v["ack"].replace(b"errorcode=0 ", b"errorcode=-1 ", 1), fields, False)
    oa = _mask_uninit(o["ack"], fields, True)
    vo = v["stdout"]
    if verb == "ltg":            # (a fix case of ltg must end its own stdout with a newline — the line goes after it)
        vo = (v["case_stdout"] + b"OCAL ERR: ocal_laser_thr_get:2348 MPD laser characteristic's slope and intercept "
              b"search failed\n" + v["flush_stdout"])
    return dict(v, ack=va, stdout=vo), dict(o, ack=oa)


def control_mcg(a, build, workroot, our):
    print("== ocal MPD characterisation (ocalmcg / ocalltg) on a fake laser: the vendor reaches the model's outcome, ours = vendor")
    dv = Daemon(place_vendor(a, build, workroot, "ocal_mcg_v"), "ocal")
    do = Daemon(place_ours(a, build, workroot, "ocal_mcg_o", our), "ocal")
    for name, verb, kw, p, loop, ranges, sweep in MCG_CASES:
        files, cmd, pred, _ = _mcg_case(name, verb, kw, p, loop, ranges)
        v = _mcg_flushed(dv, files, cmd)
        o = _mcg_flushed(do, files, cmd)
        _mcg_expect(name, verb, pred, v)
        if pred[0] == "fix":
            v, o = _mcg_fix_ack(v, o, verb)
        _cmp_axes("ocal.mcg.%s" % name, v, o, uninit=_MCG_FIELDS if verb == "mcg" else ())
        print("     %-12s %-4s vendor %s" % (name, pred[0], v["ack"].decode("latin1").strip()[:100]))
        if not sweep:
            continue
        counts = {}
        for rq in _REQ_RE.findall(v["ioctl"]):
            counts[rq] = counts.get(rq, 0) + 1
        for rq, c in counts.items():
            for at in sorted({0, 1, c // 2, c - 2, c - 1}):
                if not 0 <= at < c:
                    continue
                force = {rq: "%s@%d" % (FORCE_ERR, at)}
                fv = _case_run(dv, files, ["ocaldls 0"], cmd, force)
                fo = _case_run(do, files, ["ocaldls 0"], cmd, force)
                _cmp_axes("ocal.mcg.%s.force.%s@%d" % (name, rq, at), fv, fo,
                          uninit=_MCG_FIELDS if verb == "mcg" else ())
    # #FAITHFUL-FIX(ocal mcg step bound) — OURS ONLY (the vendor would write past its arrays): a coarse step so small that the
    # vendor's 32-bit n << 2 wraps (n just above 2^30: a few KiB for a billion points), and an infinite one. Each is refused
    # with the vendor's own answer to a count it cannot hold ("No memory for points", -1) BEFORE any array is filled: no
    # bias / modulation set (0x8002d010 / 0x8002d012) is issued, and the daemon answers on (the flush verb, the exit rc).
    files, _, _, _ = _mcg_case("nomem", "mcg", dict(), (10, 0.0, 0.5, 60.0), _LOOP1, _MCG_RANGES)
    for csc in ("0.0000000540166", "inf"):
        o = _mcg_flushed(do, files, "ocalmcg 10 %s 0.5 60.0 3" % csc)
        sweep = [rq for rq in _REQ_RE.findall(o["ioctl"]) if rq in ("8002d010", "8002d012")]
        check("ocal.mcg.step_bound.%s" % csc,
              o["ack"].startswith(b"errorcode=-1 ") and b"No memory for points" in o["case_stdout"] and not sweep
              and o["flush_stdout"] != b"",
              "ack %r stdout %r sweep requests %d" % (o["ack"][:80], o["stdout"][-160:], len(sweep)))
    fv, fo = dv.stop(), do.stop()
    check("ocal.mcg.exit", fv["rc"] == fo["rc"], "exit rc differs: v=%r o=%r" % (fv["rc"], fo["rc"]))


def _w845_probe(d, probe):
    """one W845 mutant probe in daemon d: ('mcg', case name) or ('cmd', files, command)."""
    if probe[0] == "mcg":
        nm, verb, kw, p, loop, ranges, _ = [c for c in MCG_CASES if c[0] == probe[1]][0]
        files, cmd, _, _ = _mcg_case(nm, verb, kw, p, loop, ranges)
        return _case_run(d, files, ["ocaldls 0"], cmd)
    return _case_run(d, probe[1], [], probe[2])


# W845 mutants: each MUST diverge from the vendor on at least one of its probes (on any axis), else the suite would not
# bite on that part of the port. fit — the parabola's zero crossing moved by 0.25 (OCAL_MUT_FIT); restore — the loop
# mode put back when it was found 0 as well (OCAL_MUT_RESTORE, a gate); errtext — one stderr text of the goi loader
# changed (OCAL_MUT_ERRTEXT).
_W845_MUT_PROBES = {
    "fit": [("mcg", "curv"), ("mcg", "lin")],
    "restore": [("mcg", "open0")],
    "errtext": [("cmd", {"../etc/config/goi_defaults": b"config goi 'monitor'\n\toption x '1'\n"},
                 "ocalcfgg monitor.x")],
}


def control_w845_mutants(a, build, workroot, muts):
    print("== ocal W845 MUTANTS (fit / restore gate / stderr text): every one must diverge from the vendor")
    for mname, mpath in muts:
        probes = _W845_MUT_PROBES[mname]
        dv = Daemon(place_vendor(a, build, workroot, "ocal_m845_v_" + mname), "ocal")
        av = [_w845_probe(dv, pr) for pr in probes]
        dv.stop()
        dm = Daemon(place_ours(a, build, workroot, "ocal_m845_m_" + mname, mpath), "ocal")
        am = [_w845_probe(dm, pr) for pr in probes]
        dm.stop()
        diverged = any(v["ioctl"] != m["ioctl"] or not ack_equal(v["ack"], m["ack"]) or v["stdout"] != m["stdout"]
                       or v["stderr"] != m["stderr"] for v, m in zip(av, am))
        check("ocal.mutant.%s.caught" % mname, diverged,
              "the %s mutant behaved like the vendor on every probe -> the suite would not bite" % mname)


# ---- W845: the CSV TABLE verbs on populated tables, and the goi loader on populated configs. Each case starts from a
# clean state (every /etc/optic file removed, goi_config / goi_defaults / goi_age as the case gives them), then runs its
# commands in order; every command is compared on every axis — the CSV files written included (byte for byte).
_LASER_CSV = (b"# laser reference\nType=LASER_REF;;;\n250;20.5;30.25;100\n260;21.0;31.5;200 # tail comment\n"
              b"#full comment\n270;21.75;32.0;300\n\nabc;1;2\n280;22.0;33.0\n290;23.5;34.75;400\n")
_BASE_CSV = b"Type=LASER_REF;;;\n240;19.5;29.25;50\n260;21.0;31.5;200\n275;22.25;32.5;250\n"
_LASER_CLEAN = (b"# laser reference\nType=LASER_REF;;;\n250;20.5;30.25;100\n# between\n260;21.0;31.5;200\n"
                b"270;21.75;32.0;300\n290;23.5;34.75;400\n")
_VAPD_CSV = b"Type=VAPD_BD;;\n250;45.5\n252;46.25\n# c\n260;47.0\n5\n"
_TCORR_CSV = b"Type=TEMP_EXT_CORR;\n250;251\n251;252.7\n252;-3\n"
_RSSI_CSV = b"Type=RSSI_1490_CORR;\n250;0.05\n251;1.5\n252;12\n253;0.1\n254;9.5\n"
_RANGES_T = b"config goi 'ranges'\n\toption TableTemp_ExtCorr_Min '200'\n\toption TableTemp_ExtCorr_Max '300'\n"
_L = "../etc/optic/goi_table_laser_ref.csv"
_LB = "../etc/optic/goi_table_laser_ref_base.csv"
_V = "../etc/optic/goi_table_vapd_bd.csv"
_T = "../etc/optic/goi_table_text_corr.csv"
_R = "../etc/optic/goi_table_rssi1490_corr.csv"
_GD = "../etc/config/goi_defaults"
_GC = "../etc/config/goi_config"
_GA = "../etc/optic/goi_age"
TABLE_CASES = [
    ("lread", {_L: _LASER_CSV, _LB: _BASE_CSV},
     ["ocalltr goi_table_laser_ref.csv 200 300", "ocalltr goi_table_laser_ref.csv 255 265",
      "ocalltr goi_table_laser_ref.csv 0 300", "ocalltr goi_table_laser_ref.csv 200 600",
      "ocalltr goi_table_laser_ref_base.csv 200 300", "ocallts", "ocallter 0", "ocallter 3", "ocallter 9"]),
    ("ltype", {_L: b"Type=VAPD_BD;;\n250;20.5;30.25;100\n"},
     ["ocalltr goi_table_laser_ref.csv 200 300", "ocallts", "ocallter 0"]),
    ("llong", {_L: b"Type=LASER_REF;;;\n250;20.5;30.25;100\n" + b"2" * 130 + b"\n260;21.0;31.5;200\n"},
     ["ocalltr goi_table_laser_ref.csv 200 300", "ocallts"]),
    ("lted", {_L: _LASER_CSV, _LB: _BASE_CSV}, ["ocallted 260", "ocallts", "ocallted 999"]),
    ("lted_nobase", {_L: _LASER_CSV}, ["ocallted 270"]),
    # the write verbs: ONE row each, at a row index that is a multiple of 4 (T - tmin = 52 / 60 / 64). The vendor scans
    # each row's %f / %u / %hu straight into its packed table (13-byte laser rows, 5-byte vapd / factor rows, 3-byte
    # temptrans rows), so most row slots are misaligned: the unit's kernel emulates those stores, qemu-user raises SIGBUS
    # and the vendor daemon dies (measured, W845) — so the harness cannot drive a multi-row write; the merge rules are
    # driven one row at a time against the old file's lines (replaced, inserted between, appended at the end).
    ("ltw_merge", {_L: _LASER_CLEAN},
     ["ocalltw goi_table_laser_ref.csv 200 300 260 260 7.0625 31 300 1", "ocalltr goi_table_laser_ref.csv 200 300"]),
    ("ltw_insert", {_L: _LASER_CLEAN},
     ["ocalltw goi_table_laser_ref.csv 200 300 264 264 1.5 30.1875 100 1", "ocalltr goi_table_laser_ref.csv 200 300"]),
    ("ltw_first", {_L: _LASER_CLEAN}, ["ocalltw goi_table_laser_ref.csv 200 300 240 240 1.5 30.1875 100 1"]),
    ("ltw_unset", {_L: _LASER_CLEAN}, ["ocalltw goi_table_laser_ref.csv 200 300 260 260 1.5 30.25 100 0"]),
    ("ltw_dirty", {_L: _LASER_CSV}, ["ocalltw goi_table_laser_ref.csv 200 300 260 260 7.0625 31 300 1"]),
    ("ltw_after", {_L: b"Type=LASER_REF;;;\n210;1;2;3\n"},
     ["ocalltw goi_table_laser_ref.csv 200 300 252 252 1.5 30.25 100 1"]),
    ("ltw_corrupt", {_L: b"Type=LASER_REF;;;\nx;1;2;3\n"},
     ["ocalltw goi_table_laser_ref.csv 200 300 252 252 1.5 30.25 100 1"]),
    ("ltw_none", {}, ["ocalltw goi_table_laser_ref.csv 200 300 252 252 1.5 30.25 100 1"]),
    ("ltw_eof", {_L: _LASER_CSV}, ["ocalltw goi_table_laser_ref.csv 200 300 252 252",
                                   "ocalltw goi_table_laser_ref.csv 200 300", "ocalltw"]),
    ("ltw_range", {_L: _LASER_CSV}, ["ocalltw goi_table_laser_ref.csv 200 300 100 262 1 2 3 4",
                                     "ocalltw goi_table_laser_ref.csv 0 400 0 1 1 2 3 4",
                                     "ocalltw goi_table_laser_ref.csv 200 300 250 350 1 2 3 4"]),
    ("vtw", {_V: _VAPD_CSV}, ["ocalvtw goi_table_vapd_bd.csv 200 300 252 252 46.0625 1",
                              "ocalvtr goi_table_vapd_bd.csv 200 300"]),
    ("ttw", {_T: _TCORR_CSV}, ["ocalttw goi_table_text_corr.csv 200 300 252 252 251 1",
                               "ocalttr goi_table_text_corr.csv 200 300"]),
    ("ftw", {_R: _RSSI_CSV}, ["ocalftw 3 goi_table_rssi1490_corr.csv 200 300 252 252 1.5 1",
                              "ocalftr 3 goi_table_rssi1490_corr.csv 200 300", "ocalftw 4 x.csv 200 300 252 252 1 1"]),
    ("vread", {_V: _VAPD_CSV}, ["ocalvtr goi_table_vapd_bd.csv 200 300", "ocalvts", "ocalvter 0", "ocalvter 2",
                                "ocalvter 7", "ocalvted 252", "ocalvts"]),
    ("tread", {_T: _TCORR_CSV}, ["ocalttr goi_table_text_corr.csv 200 300"]),
    ("fread", {_R: _RSSI_CSV}, ["ocalftr 3 goi_table_rssi1490_corr.csv 200 300", "ocalftr 4 x.csv 200 300"]),
    ("init", {_L: b"# keep me\nType=LASER_REF;;;\n# and me\n250;20.5;30.25;100\n# gone\n", _LB: _BASE_CSV,
              _V: b"#v\nType=VAPD_BD;;\n250;45.5\n"},
     ["ocallti 6 goi_table_laser_ref.csv", "ocalltei", "ocalvti", "ocallti 3 goi_table_vapd_bd.csv"]),
    ("ltew", {_L: _LASER_CLEAN, _LB: _BASE_CSV, _GD: _RANGES_T},
     ["ocalltew 265 22.5 33.25 150", "ocalltr goi_table_laser_ref.csv 200 300", "ocalltew 350 1 2 3"]),
    ("ltew_noranges", {_LB: _BASE_CSV}, ["ocalltew 265 22.5 33.25 150"]),
    ("ltew_dirty", {_L: _LASER_CSV, _LB: _BASE_CSV, _GD: _RANGES_T}, ["ocalltew 265 22.5 33.25 150"]),
    ("ltew_nobase", {_GD: _RANGES_T}, ["ocalltew 265 22.5 33.25 150"]),
    ("vtew", {_V: _VAPD_CSV, _GD: _RANGES_T}, ["ocalvtew 255 47.5", "ocalvtr goi_table_vapd_bd.csv 200 300"]),
    # the goi loader: goi_config over goi_defaults, lines it ignores, the laser age, cfg_next walking backwards
    ("goi", {_GD: b"config goi 'monitor'\n\toption x '1'\n\toption y '2'\nconfig 'goi' 'ranges'\n\toption z \"3\"\n",
             _GC: b"config goi 'monitor'\n\toption x '10'\nconfig other 'skip'\n\toption w '4'\n   \n"
                  b"config goi \"global\"\n\toption 'a' 'A'\n\toption b B\n\tlist l '1'\n",
             _GA: b"12345\n"},
     ["ocalcfgg monitor.x", "ocalcfgg monitor.y", "ocalcfgg LaserAge", "ocalcfgg monitor.w", "ocalcfgg ranges.z",
      "ocalcng 0 nothing", "ocalcng 0 global.b", "ocalcng 0 global.a", "ocalcng 0 monitor.w", "ocalcng 0 monitor.x",
      "ocalcng 1 nothing", "ocalcng 1 monitor.y"]),
    ("goi_age_empty", {_GD: b"config goi 'm'\n\toption k 'v'\n", _GA: b"\n"}, ["ocalcfgg m.k"]),
    # the calibration data version: set (the image version is what the /bin/sh stub answers the popen: fix/sh.stdout,
    # src/ocal/ocal_sim.c's twin on our side) and read back; the older text layout through goi_defaults
    ("cdv_nosec", {"sh.stdout": b"Image Revision 2.4.6-x\n"}, ["ocalcdvs 2026-01-01T12:00 1.2.3"]),  # no 'global': :1878
    ("cdv", {"sh.stdout": b"Image Revision 2.4.6-x\n", _GC: b"config goi 'global'\n\toption x '1'\n",
             _GD: b"config goi 'monitor'\n"},
     ["ocalcdvs 2026-01-01T12:00 1.2.3", "ocalcdvg", "ocalcdvs 2026-1-01T12:00 1.2", "ocalcdvg",
      "ocalcdvs 2026-01-01T12:00 1.2.3x", "ocalcdvg"]),
    ("cdv_old", {_GD: b"config goi 'global'\n\toption CalibrationTimestamp '2025-12-31T23:59 OCAL1.0.0.1 V3.2.1.0'\n"},
     ["ocalcdvg"]),
    ("cdv_short", {_GD: b"config goi 'global'\n\toption CalibrationTimestamp 'x; script V1.2; OCAL V7.5; FW V12345'\n"},
     ["ocalcdvg"]),
    ("cdv_noimg", {}, ["ocalcdvs 2026-01-01T12:00 1.2.3"]),
    # software_version_get: three popens in order — /proc/version, fw_printenv ver, the image version (sh.stdout.<n>)
    ("svg", {"sh.stdout.0": b"Linux version 6.18.4 (b@h) #1\n", "sh.stdout.1": b"ver=U-Boot 2011.12 (Mar 21)\n",
             "sh.stdout.2": b"Image Revision 3.2.1\n"}, ["ocalsvg"]),
    ("svg_noimg", {"sh.stdout.0": b"Linux version 6.18.4 (b@h) #1\n", "sh.stdout.1": b"ver=U-Boot 2011.12\n"},
     ["ocalsvg"]),
    ("csg", {"sh.stdout": b"goi_calibrated=1\n"}, ["ocalcsg"]),
    ("csg_bad", {"sh.stdout": b"goi_calibrated=x\n"}, ["ocalcsg"]),
]


def _table_state(d, files):
    """the case's clean state: /etc/optic emptied, goi_config empty (or the case's), goi_defaults / goi_age absent (or
    the case's), then the case's files."""
    od = d.t.p("etc/optic")
    for n in os.listdir(od):
        os.unlink(os.path.join(od, n))
    for n in os.listdir(d.t.p("fix")):
        if n.startswith("sh."):
            os.unlink(d.t.p("fix/" + n))
    if os.path.exists(d.t.p("etc/config/goi_defaults")):
        os.unlink(d.t.p("etc/config/goi_defaults"))
    open(d.t.p("etc/config/goi_config"), "wb").close()
    for rel, blob in files.items():
        _seq_guard(rel, blob)
        open(os.path.normpath(d.t.p("fix/" + rel)), "wb").write(blob)
    _epoch_n[0] += 1
    open(d.t.p("fix/epoch"), "w").write(str(_epoch_n[0]))
    d.drive("ocaldls 1")


def control_tables(a, build, workroot, our):
    print("== ocal CSV tables (populated) and the goi loader: every command, every axis, the files written")
    dv = Daemon(place_vendor(a, build, workroot, "ocal_tb_v"), "ocal")
    do = Daemon(place_ours(a, build, workroot, "ocal_tb_o", our), "ocal")
    # fields the vendor leaves unwritten (its reply shows stale stack) when the verb fails — "ours 0, vendor anything"
    unin = {"ocallter": ("temp", "ith", "se", "age"), "ocalvter": ("temp", "vref"), "ocallts": ("size",),
            "ocalvts": ("size",), "ocalcsg": ("goi_calibrated",)}
    for name, files, cmds in TABLE_CASES:
        _table_state(dv, files)
        _table_state(do, files)
        for k, cmd in enumerate(cmds):
            v, o = dv.drive(cmd), do.drive(cmd)
            _cmp_axes("ocal.table.%s.%d" % (name, k), v, o, uninit=unin.get(cmd.split()[0], ()))
            print("     %-14s %-46s vendor %s" % (name, cmd[:46], v["ack"].decode("latin1").strip()[:70]))
    # #CLONE-DELTA(ocal image revision) (DEVIATIONS §G, TASKS #657 A7): no "Image Revision" line, an /etc/peterpon_release —
    # the vendor's read fails (-1, nothing stamped), ours stamps the release's revision; LAST, the release file stays behind
    rel = {"../etc/peterpon_release": b'PETERPON_NAME="Peter-Pon"\nPETERPON_REVISION="r999"\nPETERPON_FIXES="81"\n',
           _GC: b"config goi 'global'\n\toption x '1'\n", _GD: b"config goi 'monitor'\n"}
    _table_state(dv, rel)
    _table_state(do, rel)
    v, o = dv.drive("ocalcdvs 2026-01-01T12:00 1.2.3"), do.drive("ocalcdvs 2026-01-01T12:00 1.2.3")
    vg, og = dv.drive("ocalcdvg"), do.drive("ocalcdvg")
    # (the read-back's fw_ver says "unknown": the vendor's reader takes 5+ digits / dots after "FW V", our revision is "r999")
    check("ocal.table.cdv_release.declared", v["ack"].startswith(b"errorcode=-1") and o["ack"].startswith(b"errorcode=0")
          and vg["ack"].startswith(b"errorcode=-1") and og["ack"].startswith(b"errorcode=0 timestamp=2026-01-01T12:00 ")
          and b" fw_ver=unknown " in og["ack"],
          "the declared difference did not show: v=%r o=%r vg=%r og=%r" % (v["ack"], o["ack"], vg["ack"], og["ack"]))
    fv, fo = dv.stop(), do.stop()
    check("ocal.table.exit", fv["rc"] == fo["rc"], "exit rc differs: v=%r o=%r" % (fv["rc"], fo["rc"]))


# ---- W845: ocal_optic_drv_init on a POPULATED calibration: RECONFIG, the goi engine (its first phase — the sanitizer,
# with its stdout / stderr lines and goi_config rewritten when it changed something — then the calibration sent: the nine
# SETs and the four tables, the engine `optic config_apply` runs), then the GOI status poll. goi_defaults and the CSV
# tables are the ones cases/optic.py drives (OUR shipped goi_defaults, a minimal valid CSV set); the goi_config variants
# are its CONFIG_APPLY_CASES plus the sanitizer's other arms. The status reads 1 (done) unless a case says otherwise.
def _odi_inputs():
    import importlib
    op = importlib.import_module("optic")
    gd = open(op.OUR_GOI_DEFAULTS, "rb").read()
    csv = {_L: op._LASER_CSV.encode(), _LB: op._LASER_BASE_CSV.encode(), _V: op._VAPD_CSV.encode(),
           _R: op._RSSI_CSV.encode(), _T: op._TEXT_CSV.encode(), _GA: b"4242\n",
           "ior/4010c907.bin": bytes([1]) + bytes(15)}
    return op, gd, csv


def _odi_cases():
    op, gd, csv = _odi_inputs()
    cal = op._CFG_CAL.encode()
    def case(cfg, defaults=gd, **extra):
        f = dict(csv)
        f[_GD] = defaults
        f[_GC] = cfg
        f.update(extra)
        return f
    nomove = gd.replace(b'\toption VAPD_offset                          "3.0"', b"")
    noen = gd.replace(b'\toption VAPD_enable                            "1"', b"")
    st = lambda b: bytes([b]) + bytes(15)
    # the 101st read decides (@0x4076b0: the counter 100 is tested BEFORE its decrement): 255 = restart, else 256 more
    restart = st(255) * 101 + st(1)
    norestart = st(255) * 100 + st(1)
    # 255 replies, cyclic (a .seq stays under 4,096 B — _seq_guard): read 100 (the 101st) is 7 = 256 more reads, read 356
    # (the 357th, entry 101) is 255 = restart; the second RECONFIG is forced to fail, which ends the verb. An off-by-one
    # in either count reads a 7 at the decision and keeps polling until the drive times out.
    longwait = st(7) * 101 + st(255) + st(7) * 153
    return [
        ("cal", case(cal), True),
        ("legacy", case(op._CFG_LEGACY.encode()), False),
        ("tscal", case(op._cfg_tscal("0.52").encode()), False),
        ("uncal", case(op._CFG_EMPTY.encode()), False),
        ("vapd", case(cal + b"\nconfig goi 'temperature_tables'\n\toption Tref '310'\n\toption VAPD_bd_ref '46.0625'\n"
                            b"\toption VAPD_scal_ref '0.05'\n"), False),
        ("vapd_nocsv", case(cal + b"\nconfig goi 'temperature_tables'\n\toption Tref '310'\n\toption VAPD_bd_ref '45'\n",
                            **{_V: None}), False),
        ("moved", case(cal + b"\nconfig goi 'temperature_tables'\n\toption VAPD_offset '2.5'\n", nomove), False),
        ("enable", case(cal, noen), False),
        ("odd_lines", case(cal + b"config other 'x'\n\toption y '1'\n  \n\tlist l 'a'\n"), False),
        ("nodefaults", case(cal, None), False),
        # the table steps' own lines (the builders' loads and type checks, stderr) on missing / odd CSVs
        ("no_csv", case(cal, **{_L: None, _LB: None, _V: None, _R: None, _T: None}), False),
        ("no_laser", case(cal, **{_L: None}), False),
        ("no_rssi", case(cal, **{_R: None}), False),
        ("no_text", case(cal, **{_T: None}), False),
        ("csv_type", case(cal, **{_L: op._RSSI_CSV.encode(), _R: op._TEXT_CSV.encode(), _T: op._VAPD_CSV.encode(),
                                  _V: op._LASER_CSV.encode()}), False),
        ("csv_rows", case(cal, **{_L: op._LASER_CSV.encode() + b"abc\n306;6.5\n305;6.0;120;0\n2000;1;1;1\n",
                                  _R: op._RSSI_CSV.encode() + b"301;x\n\n302;1.5;7\n",
                                  _T: op._TEXT_CSV.encode() + b"291\n292;293\n"}), False),
        # the per-Kelvin span (ranges.TableTemp_ExtCorr_Min / _Max): one Kelvin, Max = Min - 1, Max < Min - 1
        ("span_one", case(cal + b"\nconfig goi 'ranges'\n\toption TableTemp_ExtCorr_Min '305'\n"
                                b"\toption TableTemp_ExtCorr_Max '305'\n"), False),
        ("span_empty", case(cal + b"\nconfig goi 'ranges'\n\toption TableTemp_ExtCorr_Min '305'\n"
                                  b"\toption TableTemp_ExtCorr_Max '304'\n"), False),
        ("span_inv", case(cal + b"\nconfig goi 'ranges'\n\toption TableTemp_ExtCorr_Min '305'\n"
                                b"\toption TableTemp_ExtCorr_Max '250'\n"), False),
        ("restart", case(cal, **{"ior/4010c907.seq": restart}), False),
        ("norestart", case(cal, **{"ior/4010c907.seq": norestart}), False),
        ("longwait", case(cal, **{"ior/4010c907.seq": longwait, "force/2000c806": b"-5@1"}), False),
    ]


# the payloads the ioctl axis cannot compare: mpd_cfg / bosa_rx_cfg / bosa_tx_cfg carry the vendor's uninitialised
# stack in fields no goi_config feeds (ours 0 — DEVIATIONS §G "optic KEEP mpd_cfg.rogue_intraburst + bosa_rx_cfg /
# bosa_tx_cfg thresholds"; cases/optic.py checks every goi_config-fed field of them through its goi_decode cross-check)
# and goi_table_set carries a heap POINTER to the rows (its rows are compared below, through fakedev's / ocal_sim's
# tableset dump, pad-masked). fakedev's per-byte hex is not zero-padded, so the payloads are masked whole; the request,
# its size and its place in the stream are still compared.
_ODI_MASKED = ("0x8064cc00", "0x8016cf00", "0x8022cf02", "0x800ac905")


# #FAITHFUL-FIX(ocal goi range line) (DEVIATIONS §G): the vendor's over-current line names the int16 list's key at the
# same index and prints the double's two words as "%d"s; ours names the key, its value and the limit. The line is
# compared as its place in the stream (what follows it — "removed from" — and which key is removed are still compared).
_RANGE_LINE = re.compile(r"[\w.]+ = -?[\w.+-]+ is out of range \(> -?\d+\) \.\.")


def _odi_norm(ax):
    if isinstance(ax.get("files"), dict) and "out/tableset.log" in ax["files"]:
        ax = dict(ax, files={k: v for k, v in ax["files"].items() if k != "out/tableset.log"})   # compared masked, below
    if "stderr" in ax:
        ax = dict(ax, stderr=_RANGE_LINE.sub("<over-current range line>", ax["stderr"].decode("latin1")).encode("latin1"))
    out = []
    for line in ax["ioctl"].split("\n"):
        if any(("req=%s " % r) in line for r in _ODI_MASKED):
            line = re.sub(r" in=\S+", " in=<masked>", line)
        out.append(line)
    return dict(ax, ioctl="\n".join(out))


def _odi_clear(d):
    """a case's status sequence and forced errors do not outlive it"""
    for rel in ("fix/ior/4010c907.seq",):
        if os.path.exists(d.t.p(rel)):
            os.unlink(d.t.p(rel))
    if os.path.isdir(d.t.p("fix/force")):
        for n in os.listdir(d.t.p("fix/force")):
            os.unlink(d.t.p("fix/force/" + n))


def _odi_tables(d):
    """the goi_table_set rows of the last drive (fakedev.c / ocal_sim.c tblset_dump), pad-masked as cases/optic.py masks
    them (the vendor's uninitialised heap pads, DEVIATIONS §G) — and the log emptied for the next drive"""
    import importlib
    op = importlib.import_module("optic")
    path = d.t.p("out/tableset.log")
    blob = open(path, "rb").read() if os.path.exists(path) else b""
    if os.path.exists(path):
        os.unlink(path)
    out = []
    for line in blob.decode("latin1").splitlines():
        f = line.split()
        if f and f[0] == "S":
            ty, cnt = int(f[1]), int(f[2])
            out.append((ty, cnt, op._mask(ty, bytes.fromhex(f[3]) if len(f) > 3 else b"").hex()))
    return out


# #CLONE-DELTA(optic default row) (DEVIATIONS §G): a VAPD CSV with no row loads ONE default row whose valid byte the
# vendor never writes (heap). optic_cal.c fixes the arm stock took in the optic CLI contexts measured (set: the table is
# extrapolated and sent); in these two ocal cases the vendor's byte read 0 — "no vapd values for inter/extrapolation
# defined" and an empty VAPD table. That line and the type-4 rows are not compared there; everything else is.
_ODI_DEFAULT_VAPD = {"no_csv", "csv_type"}
_NO_VAPD = b"no vapd values for inter/extrapolation defined\n"


def _odi_default_vapd(ax, tables):
    ax = dict(ax, stderr=ax["stderr"].replace(_NO_VAPD, b""))
    return ax, [t for t in tables if t[0] != 4]


def _odi_cmp(label, v, o, tv, to, default_vapd=False):
    if default_vapd:
        v, tv = _odi_default_vapd(v, tv)
        o, to = _odi_default_vapd(o, to)
    _cmp_axes(label, _odi_norm(v), _odi_norm(o))
    bad = [(a, b) for a, b in zip(tv, to) if a != b]
    check(label + ".tables", tv == to, "goi_table_set rows differ: %d vs %d tables, first: %s" % (
        len(tv), len(to), [(a[:2], b[:2]) for a, b in bad[:1]] or "(count)"))


def control_odi(a, build, workroot, our):
    print("== ocal ocalodi on populated calibrations: RECONFIG, the goi engine (sanitizer + config_apply), the status poll")
    dv = Daemon(place_vendor(a, build, workroot, "ocal_odi_v"), "ocal")
    do = Daemon(place_ours(a, build, workroot, "ocal_odi_o", our), "ocal")
    for d in (dv, do):
        open(d.t.p("fix/tblset"), "w").close()        # fakedev / ocal_sim dump goi_table_set's out-of-band rows
    for name, files, sweep in _odi_cases():
        present = {k: v for k, v in files.items() if v is not None}
        for d in (dv, do):
            _odi_clear(d)
            os.makedirs(d.t.p("fix/force"), exist_ok=True)
            _table_state(d, present)
            if files.get(_GD, b"") is None and os.path.exists(d.t.p("etc/config/goi_defaults")):
                os.unlink(d.t.p("etc/config/goi_defaults"))
        for d in (dv, do):
            _odi_tables(d)
        v, o = dv.drive("ocalodi", timeout=120), do.drive("ocalodi", timeout=120)   # longwait: 359 reads x 50 ms under qemu
        _odi_cmp("ocal.odi.%s" % name, v, o, _odi_tables(dv), _odi_tables(do), name in _ODI_DEFAULT_VAPD)
        print("     %-11s vendor %s | %s" % (name, v["ack"].decode("latin1").strip(),
                                            v["stdout"].decode("latin1").replace("\n", "/")[:110]))
        if not v["ack"].startswith(b"errorcode="):
            broken("odi case %s: the vendor gave no reply (%r)" % (name, v["ack"][:80]))
        if not sweep:
            continue
        counts = {}
        for rq in _REQ_RE.findall(v["ioctl"]):
            counts[rq] = counts.get(rq, 0) + 1
        for rq, c in counts.items():
            for at in sorted({0, c - 1}):
                for d in (dv, do):
                    _table_state(d, present)
                    _odi_tables(d)
                force = {rq: "%s@%d" % (FORCE_ERR, at)}
                fv = _drive_forced(dv, "ocalodi", force)
                fo = _drive_forced(do, "ocalodi", force)
                _odi_cmp("ocal.odi.%s.force.%s@%d" % (name, rq, at), fv, fo, _odi_tables(dv), _odi_tables(do))
    # GOI_STATUS_GET's error map (@0x4076d6: -18..-2 through a byte table, anything else -1), both edges and outside
    files = {k: v for k, v in _odi_cases()[0][1].items() if v is not None}
    for code in (-19, -18, -17, -12, -11, -10, -3, -2, -1, 1):
        for d in (dv, do):
            _odi_clear(d)
            _table_state(d, files)
            _odi_tables(d)
        force = {"4010c907": str(code)}
        fv = _drive_forced(dv, "ocalodi", force)
        fo = _drive_forced(do, "ocalodi", force)
        _odi_cmp("ocal.odi.status_err%d" % code, fv, fo, _odi_tables(dv), _odi_tables(do))
        print("     status %-4d vendor %s" % (code, fv["ack"].decode("latin1").strip()))
    fv, fo = dv.stop(), do.stop()
    check("ocal.odi.exit", fv["rc"] == fo["rc"], "exit rc differs: v=%r o=%r" % (fv["rc"], fo["rc"]))


OUR_BINS = [
    ("--our-ocal", "OUR ocal daemon (static build/mips/ocal_test): run the ocal our-vs-vendor controls"),
    ("--our-ocal-mut1", "the mutant daemon (ocal_bert_get wrong offset, build/mips/ocal_test_mut1)"),
    ("--our-ocal-mut-gate", "printer mutant: the ERR level test signed (build/mips/ocal_test_mut_gate, W843)"),
    ("--our-ocal-mut-text", "printer mutant: one site's text changed (build/mips/ocal_test_mut_text, W843)"),
    ("--our-ocal-mut-fit", "W845 mutant: the characterisation's fit moves x0 (build/mips/ocal_test_mut_fit)"),
    ("--our-ocal-mut-restore", "W845 mutant: the loop-mode restore gate widened (build/mips/ocal_test_mut_restore)"),
    ("--our-ocal-mut-errtext", "W845 mutant: one goi-loader stderr text changed (build/mips/ocal_test_mut_errtext)"),
]


def run(a, build, workroot):
    control_determinism(a, build, workroot)
    if a.our_ocal:
        if not os.path.isfile(a.our_ocal):
            broken("--our-ocal is not a file: %s" % a.our_ocal)
        control_ours(a, build, workroot, os.path.realpath(a.our_ocal))
        control_clg_seq(a, build, workroot, os.path.realpath(a.our_ocal))
        control_force(a, build, workroot, os.path.realpath(a.our_ocal))
        control_force_at(a, build, workroot, os.path.realpath(a.our_ocal))
        control_levels(a, build, workroot, os.path.realpath(a.our_ocal))
        control_fixture_cases(a, build, workroot, os.path.realpath(a.our_ocal))
        control_mcg(a, build, workroot, os.path.realpath(a.our_ocal))
        control_tables(a, build, workroot, os.path.realpath(a.our_ocal))
        control_odi(a, build, workroot, os.path.realpath(a.our_ocal))
    if a.our_ocal_mut1:
        if not os.path.isfile(a.our_ocal_mut1):
            broken("--our-ocal-mut1 is not a file: %s" % a.our_ocal_mut1)
        control_mutant(a, build, workroot, os.path.realpath(a.our_ocal_mut1))
    muts = [(n, getattr(a, "our_ocal_mut_" + n, None)) for n in ("gate", "text")]
    if all(p for _, p in muts):
        for n, p in muts:
            if not os.path.isfile(p):
                broken("--our-ocal-mut-%s is not a file: %s" % (n, p))
        control_print_mutants(a, build, workroot, [(n, os.path.realpath(p)) for n, p in muts])
    muts = [(n, getattr(a, "our_ocal_mut_" + n, None)) for n in ("fit", "restore", "errtext")]
    if all(p for _, p in muts):
        for n, p in muts:
            if not os.path.isfile(p):
                broken("--our-ocal-mut-%s is not a file: %s" % (n, p))
        control_w845_mutants(a, build, workroot, [(n, os.path.realpath(p)) for n, p in muts])


def register(h):
    h.add_tool("ocal", 60, "ocal", OUR_BINS, run)
