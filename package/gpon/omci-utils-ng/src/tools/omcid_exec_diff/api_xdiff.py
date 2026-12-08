#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""api_xdiff.py - OUR omcid's ubus API (TASKS #632 N1.0) against its own command line, in the omcid_exec_diff chroot.

DESIGN_N1_UBUS_API §4 N1.0's proofs, run on the REAL daemon (build/mips/omcid_xdiff: the daemon's sources + the fake GPON
driver's wrap) fed recorded OLT sessions, with the IMAGE's ubusd and `ubus` CLI (R6: build_dir/.../root-lantiq, never
stock2's). One daemon per session; the checks run between frames (the session's step hook) and after the feed.

    api_xdiff.py --ours build/mips/omcid_xdiff [--session NAME ... | --all] [--checks LIST] [--json OUT] [--work DIR]
    api_xdiff.py --ours ... --mutants [--only SITE] [--session NAME]   each bump-site / cursor / renderer / detector mutant must
                                                           FAIL its scenario (on the hand feed, or the first --session)
    api_xdiff.py --selftest                                the text parsers and the comparators on known answers

  (W914, TASKS #658 D3: omcid has ONE transport — its command line, stock2's FIFO pipe until then, is the ubus method `cli`;
  "the pipe" below is that method, through the wire client, and `omci_pipe` its front end.)
  --checks (comma list; default all but mutants):
    equiv     A2 (i)  md + meg of every ME (one pipe request) == mib.dump, one call AND every page of a 4096-byte paging;
                      D38 (W815; W813's D12 mask check reversed): every credential the rule names (omio_secret_attr,
                      compiled) is IN CLEAR in mib.dump, no "secret" / "masked" member anywhere, and the pre-W815 argument
                      {mask_secret: true} changes nothing (ignored);
                      (ii) meadg C I A for every A in 1..16 == me.get {attrs: [1..16]} (value bytes, errorcodes); one reply
                      also through the image's `ubus` CLI == the wire client's — at the session's end and after a MIB reset;
                      W1230 `profile_resolve` (profile_resolve_doc): an empty draft = the profile in force, one option's
                      draft re-registers for it, a refusal names the option, the ubus CLI == the wire client (the session's
                      argv start: its refusal; the UCI half runs in identmatrix's sessions);
                      W914 `cli` itself (cli_method_equiv): md through the wire client == through the image's ubus CLI == through OUR
                      omci_pipe in the chroot; a three-page reply (md repeated) paged across the two clients == its text; a
                      ticket nobody holds -> gone; no argument -> invalid
    property  R2 / §3.3: mib.state + mib.dump at EVERY frame: the same (gen, seq) never names two different MIBs (the
                      attributes and alarms that change with NO frame — measured back to back — excluded and listed)
    events    A4: `omcid` + `omcid.omci` subscribed from the start: one omcid.omci event per ring record (direction, flags,
                      length, the bytes outside the credential rule's marks); mib.reset events == gen moves; olt.identity ==
                      the OLT-G the OLT Set; TASKS #632 N2.7: one omci.refused per transmitted refusal in the recording (the
                      detectors' rule restated, det_refusals; a HELD answer — recorded DROPPED, never sent — is none: W897,
                      and the check makes one itself, an rmr injection of a Get of ME 65500 at the end, so its count never
                      depends on which other checks ran), in order, with `fresh` per the cycle's signatures; one
                      omci.provisioned per cycle at most; status detect's counters == the events; omci_stats.json written,
                      its downstream stamp after omcid's start (W832: the counters' loop clock)
    race      A3: 100 iterations — an OLT MIB reset (and a Set) released while a paged mib.dump is in flight, alternating
                      with me.get and pipe md / meadg: the daemon stays up, every one-call dump carries one gen, a paged dump
                      that crosses a reset answers "changed", never a mixed page set. TASKS #632 step 3 (W830): every 4th
                      iteration also has ONE pipe request IN FLIGHT across the reset (W758's crash shape, with no MIB-quiet
                      gate any more): `md` and `meadg 2 0 1` in turn, each answers whole (md's Found count = its rows), the
                      daemon stays up
    latency   R4: a Get released while a full mib.dump runs, vs released idle (wall ms under qemu) + status api.max_ms
    r1        R1: a subscriber that never reads; then ubusd STOPPED (SIGSTOP) while frames flow — omcid keeps answering the
                      OLT, status events.*.dropped counts the drops once ubusd runs again; a `cli` md STARTED during the stop
                      is answered whole once ubusd runs again (W914: the command line rides ubusd now)
    consumers TASKS #632 N1.2+ (DESIGN_N1 §4 N1.2 (ii)): at the provisioned state and at the end, the CONSUMERS themselves on the
                      image's ucode in a box beside the chroot (its ubusd socket bound in; W914: no pipe FIFOs). Since #658 W910 they read
                      omcid's API only, so (W906) the shipped program — omci_mib --json, loading mem_admit.uc first — reads
                      OUR omcid's API, and THE ORACLE ROUTE reads the same MIB as TEXT: md / meg through the real omci_pipe,
                      the tests' parser (src/mib/test/pipe_oracle.uc, not installed) into a mib.dump, answered by the API model
                      (tools/fake_omcid_api.uc) to the SAME module (mib.uc) in one process; what text cannot carry (mib.state)
                      is taken from the API. (omci_model went with the service model, TASKS #672.) The documents equal but
                      the declared fields (MIB_DECLARED; SysUpTime a clock); N1.4 rpcd's
                      identity read-back: me.get raw == meadg hex for ONU-G 256/1, 256/2, ONU2-G 257/1, ME 7 7/1
    identmatrix TASKS #632 N1.4 over #621 Step 3's identity matrix: per IDENT_CASES configuration (ident_matrix.py's), one
                      session of OUR omcid in its UCI start with those gpon.onu identity options, then the same four
                      me.get == meadg pairs at the end; fails unless every attribute took at least two values (not in the
                      default --checks; ~40 s a case)
    facts     TASKS #632 N1.1 / N1.5 (DESIGN_N1 §2.5): at EVERY frame, status's olt / mib_state against the SAME run's
                      references — the feed itself (the last baseline OLT-G Set naming the vendor: what the in-process hook's
                      OLT datagram carried until TASKS #632 N2.3 retired the datagrams and /tmp/hook_olt_type), the MIB resets
                      FED (TASKS #632 step 3: until then the stats page's MIB-reset counter, which this harness no longer
                      creates) and `meadg 2 0 1` (pon_watch's MIB key until N1.5; status's recipe_cycle went with the recipe
                      executor, TASKS #672); step 3: status's `omci` counts (the monitor's liveness
                      signal) == the feed (every message fed, its requests; at the end with the frames other checks injected,
                      Live.extra) and the driver's send log (the answers it took);
                      at the end omcid.json's facts == status's (the 1-s coalesced rewrite). An extended (0x0B) OLT-G Set / MIB
                      reset before a checkpoint makes a status.olt / resets.olt difference EXPECTED (R5)
    restart   TASKS #632 W832 (not in the default --checks): omcid restarted in one boot (N2.7's "restart together") — a first
                      daemon on the feed + two Gets and the pipe's `quit` at its end (the second Get inside the document's 5-s
                      rate limit: only the orderly end's write holds it), its omci_stats.json placed in a second daemon's chroot,
                      the feed again (no Gets):
                      the second document CONTINUES the first (attaches 2, created_s kept, every downstream counter = first + feed,
                      upstream >= the first's) and its syslog says so; the counters are omcid's memory since W832 (lib_hook's
                      stats page outlived each omcid until then)
    stuck     TASKS #632 step 3 (W830, not in the default --checks): the monitor's omcid-stuck check — its own parse of
                      omcid.json and its verdict code (src/monitor/stuck_probe.c: mon_stuck_doc / mon_stuck_page /
                      mon_stuck_drv, the driver's count from a file this harness keeps = the frames released) — on THIS
                      daemon, after the feed: ALIVE (Gets every 0.5 s, 40 s: no verdict), SLOW (a long MIB upload with the
                      daemon SIGSTOPped 0.6 s of every second, 60 s: no verdict), HANG (SIGSTOP, frames 2/s: verdict A within
                      45 s), RECOVER (SIGCONT, Gets 30 s: no new verdict), HANG2 (SIGSTOP again: a second verdict A — the
                      check re-armed). The daemon is always SIGCONTed before the end
  (W906, TASKS #658 D3: the write methods me.set / me.create / me.delete / simulate and the document methods omci_stats /
  rules.doc / recipe.last / olt_requests / status {seq} were removed — no product caller; the command pipe is the one write path
  and the files omcid writes the one document path — and with them the `writes` and `docs` checks.)
  sessions: CORPUS below (the 14 usable tester sessions + the live unit's end state of omcid_exec_diff's PHASE 3b table) and
            the hand feed (`hand`); --all = every one whose inputs exist.

EXIT 0 every check passed; 1 a difference / a failed property / a surviving mutant; 2 BROKEN PROBE (no daemon loop, no
ubusd, no omcid object, nothing compared).
"""
import argparse, hashlib, json, os, re, shutil, signal, socket, struct, subprocess, sys, tempfile, threading, time, types

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "src", "omcid", "test"))
import omcid_exec_diff as ox  # noqa: E402
import image_box  # noqa: E402  (tools/image_box.py, on the path omcid_exec_diff put it on: the consumers' box, W929)
import ubus_wire as uw  # noqa: E402
sys.path.insert(0, os.path.join(HERE, "..", "..", "src", "common"))
import omci_log  # noqa: E402  (TASKS #632 N2.6: omcid's own log, and the version-2 ring)
import cli_xdiff  # noqa: E402
import status_check  # noqa: E402  (W1150: the TV document's shape is the status schema's, tool `tv`)

REPO = cli_xdiff.ROOT_REPO
TOP = os.path.realpath(os.path.join(HERE, "..", ".."))
XDIFF_OBJ_DIR = "build/mips/omcidobj/"    # the daemon's objects, one per source (src/omcid/tool.mk OMCID_OBJS, W1438)
IMAGE_ROOT = os.path.join(REPO, "openwrt-build/openwrt/build_dir/target-mips_24kc_musl/root-lantiq")
TL = os.path.join(REPO, "port_scoping/tester_logs")
LIVE_DIR = os.path.join(REPO, "device_backup/live_baseline_r649_stock2omcid_20261014")
SENT = 4343.4343                 # the settle value that marks "the feed is over: run the end checks now"
SOCK = "var/run/ubus.sock"

CORPUS = ["2026-10-02_r604_tester2_pptp_2h", "2026-10-02_r604_tester2_veip", "2026-10-02_r604_wacke_pptp",
          "2026-10-02_r604_wacke_veip", "2026-10-03_r605_pedro-live", "2026-10-05_r614_wacke_pptp",
          "2026-10-05_r614_wacke_veip", "2026-10-07_r621_wacke_pptp", "2026-10-07_r621_wacke_veip",
          "2026-10-11_anime4000_veip_2", "2026-10-11_wacke_tr069", "2026-10-11_wacke_tr069_run2", "2026-10-12_fs_r647",
          "2026-10-13_anime4000_veip_multivlan", "live"]

NOTES = []

# DESIGN_N1 §4 (g1): every method of the glue's table (sysglue/ubus_glue.c g_methods) and the check here that holds it equal
# to its pipe twin or measures it — port_scoping/scripts/gate_632_api.py fails a method without a row, or a row whose check is
# not a function of this file
METHOD_CASES = {
    "status": "cli_cross",            # through the image's ubus CLI == the wire client; events / api blocks read by r1, latency
    "mib.state": "Property",          # every checkpoint's (gen, seq) == the page's
    "mib.dump": "equiv_dump",         # == md + meg of every ME, one call and paged
    "me.get": "equiv_attr",           # == meadg C I A for A in 1..16
    "cli": "cli_method_equiv",        # W914: stock2's command line on the API — the wire client == the image's ubus CLI == OUR
                                      # omci_pipe; the pages of a long reply across clients; gone / invalid
    "services": "services_doc",       # TASKS #672 (W970 §2.2): the Service Map document is schema-valid; == through the image's
                                      # ubus CLI (cli_cross)
    "tv": "tv_doc",                   # W1150: the TV document is valid for the status schema's tool `tv`, its set-up the Service
                                      # Map's; == through the image's ubus CLI (cli_cross)
    "olt_asked": "olt_asked_doc",     # W1158: the ledger of what the OLT asked is valid for the status schema's tool `olt_asked`,
                                      # counts every fed OLT request; the file omcid wrote is valid too; == through the ubus CLI
    "profile_resolve": "profile_resolve_doc",  # W1230: the draft's preview — an empty draft is the profile in force (same, the
                                      # status document's persona key, nothing to plan); a draft of one option changes it (plan,
                                      # its change listed); a refused draft / no set answered with the reason; == the ubus CLI
    "profile_export": "profile_export_doc",   # W1189 (package C2): the profile in force as ONE device entry — exactly its four
                                      # members, the base the status document names, every change a row of its form; twice the
                                      # same; == through the image's ubus CLI (cli_cross)
    "unit_cells": "unit_cells_doc",   # W1446 ED3: the editor's read of the card identity — the six kinds at their widths, every
                                      # cell a kind of a card (class 5 / 6) with a default (and a unit value) of exactly its size,
                                      # no coordinate twice; twice the same
    "reload": "check_session",        # the events check's reregister; omcid_exec_diff.py --reload (TASKS #620)
    "reregister": "check_session",
}


def broken(msg):
    print("api_xdiff: BROKEN PROBE: " + msg, flush=True)
    sys.exit(2)


def note(what):
    NOTES.append(what)
    print("  " + what, flush=True)


# ============================================================================================ the pipe's text
MD_ROW = re.compile(r"^\|\s+(\d+) \|\s+(\d+) \(0x[0-9a-f]{4}\) \| (.*?)( \(hidden\))?$")
ATTR_HDR = re.compile(r"^\s*(\d+) (.*?) +(\d+)b (\S*) *([RWSAOUTPNEY-]{11})$")
DASH = "-" * 79


def parse_md(text):
    """[(class, inst, name, hidden)] and the "Found N" count"""
    rows, found = [], None
    for l in text.split("\n"):
        m = re.match(r"^Found (\d+) Managed Entities", l)
        if m:
            found = int(m.group(1))
        m = MD_ROW.match(l)
        if m:
            rows.append((int(m.group(1)), int(m.group(2)), m.group(3), bool(m.group(4))))
    return rows, found


def parse_meg(text):
    """one meg reply (stock2's dump text, omcid_cli.c mer_text) -> {class, inst, name, upload, alarms, attrs{n: {...}}}
    or {"errorcode": N} for an error reply. A value: raw hex (size 1/2/4 from the number, NO_SWAP / other from the 0x
    tokens), rows [hex per row] for a table, or error text."""
    out = {"attrs": {}}
    m = re.search(r"^Class ID    = (\d+) \((.*)\)\nInstance ID = (\d+)\nUpload      = (\S+)\nAlarms      = (.*?)\n" + DASH,
                  text, re.S | re.M)
    if not m:
        e = re.match(r"^errorcode=(-?\d+)\n", text)
        return {"errorcode": int(e.group(1)) if e else None}
    out["class"], out["name"], out["inst"], out["upload"] = int(m.group(1)), m.group(2), int(m.group(3)), m.group(4)
    al = m.group(5).replace("\n", " ").split()
    out["alarms"] = None if al == ["-"] else "".join(t[2:] for t in al)
    blocks = text[m.end():].split(DASH)
    for b in blocks:
        b = b.strip("\n")
        if not b or b.startswith("Legend") or b.startswith("R:") or "errorcode=" in b.split("\n")[0]:
            continue
        lines = b.split("\n")
        h = ATTR_HDR.match(lines[0])
        if not h:
            continue
        n, size, fmt, props = int(h.group(1)) + 1, int(h.group(3)), h.group(4), h.group(5)
        body = [l[3:] if l.startswith("   ") else l for l in lines[1:]]
        a = {"name": h.group(2).rstrip(), "size": size, "fmt": fmt, "props": props}
        tok = lambda s: [t[2:] for t in s.split() if t.startswith("0x")]
        if props[6] == "T":                               # TABLE (prop bit 6: RWSAOUTPNEY)
            joined = "\n".join(body)
            if "table get error" in joined:
                a["error"] = joined.strip()
            else:
                hx = "".join(tok(joined))
                step = 2 * size if size else max(len(hx), 2)
                a["rows"] = [hx[i:i + step] for i in range(0, len(hx), step)] if hx else []
        elif props[7] == "P":                            # NO_SWAP (prop bit 7): the hex line, then its ASCII line
            a["raw"] = "".join(tok(body[0] if body else ""))
        elif size in (1, 2, 4):
            v = re.match(r"^0x([0-9a-f]+)", (body[0] if body else "").strip())
            a["raw"] = v.group(1).rjust(2 * size, "0") if v else None
        else:
            a["raw"] = "".join(tok(" ".join(body)))
        out["attrs"][n] = a
    return out


def split_megs(text):
    """one multi-command meg reply -> each meg's own text: every meg reply ends with the legend (its first line
    "R - Readable ...") and "errorcode=N\\n" (an error reply puts its own errorcode line BEFORE the legend)"""
    out, pos = [], 0
    for m in re.finditer(r"R - Readable.*?errorcode=-?\d+\n", text, re.S):
        out.append(text[pos:m.end()])
        pos = m.end()
    return out


# ========================================================================================== the session runner
class Live:
    """one running session's handles: the chroot, the wire client, the pipe"""
    def __init__(self, root, pr, work, tag):
        self.root, self.pr, self.work, self.tag = root, pr, work, tag
        self.c = None
        self.sub = None
        self.k = 0               # frames fed so far (the next injected frame's index)
        self.extra = []          # (TASKS #632 step 3) every frame a check injected beyond the session's feed, in order

    def sock(self):
        return self.root.p(SOCK)

    def client(self):
        if self.c is None:
            self.c = uw.Client(self.sock(), timeout=600)
        return self.c

    def call(self, method, data=None, timeout=600):
        st, rep = self.client().call("omcid", method, data or {}, timeout=timeout)
        if st != 0:
            return {"_status": st}
        return rep

    def pipe(self, req):
        """one request to OUR omcid's command line — its ubus method `cli` since W914 (the FIFO pipe went), every page joined"""
        rep = cli_xdiff.transact(self.root.R, req.encode() if isinstance(req, str) else req, first_ms=60000, total_ms=900000,
                                 via="cli")
        return (rep or b"").decode("latin-1")

    def ubus_cli(self, method, data, timeout=300):
        r = ox.run_in(self.root.R, ["/bin/ubus", "-s", "/" + SOCK, "-t", "200", "call", "omcid", method, json.dumps(data)],
                      timeout=timeout, env={"PATH": "/bin:/sbin:/usr/bin", "QEMU_CPU": ox.QCPU})
        try:
            return r.returncode, json.loads(r.stdout.decode()) if r.stdout.strip() else None, r.stderr.decode()[-300:]
        except ValueError:
            return r.returncode, None, r.stdout.decode()[-300:]

    def trim(self, cap=8 << 20):
        """the fake driver's out/ioctl.log (every getter of every dump is a record): emptied past `cap` bytes — the session
        loop re-reads the whole file to find each frame's pop marker, so a log of hundreds of MB makes every frame slow
        (measured: 600 MB after 1205 of fs_r647's frames). Safe: the model opens it O_APPEND per record, and this harness
        attributes no driver call to a frame."""
        p = self.root.p("out/ioctl.log")
        try:
            if os.path.getsize(p) > cap:
                os.truncate(p, 0)
        except OSError:
            pass

    # ---- frames injected after the feed (the fake driver reads /fix/feed/<k>.bin lazily, up to the release count)
    def inject(self, frame, wait_reply=True, timeout=60.0):
        self.trim()
        k = self.k
        open(self.root.p("fix/feed/%04d.bin" % k), "wb").write(frame)
        self.extra.append({"frame": frame})
        n_tx = len(ox.tx_lines(self.root))
        t0 = time.monotonic()
        self.root.release(k + 1)
        self.k = k + 1
        tci = struct.unpack(">H", frame[:2])[0]
        if not wait_reply:
            return None, t0
        def got():
            for m in ox.tx_lines(self.root)[n_tx:]:
                if len(m) >= 8 and struct.unpack(">H", m[:2])[0] == tci and m[2] & 0x20:
                    return m
            return None
        rep = ox.wait_for(got, timeout, step=0.005)
        return rep, time.monotonic() - t0


# W836 (2026-10-21): the hand feed carries REFUSALS around its MIB reset, so the events check's detector rules (det_check) have
# something to hold on every run, the mutants' default feed included: a Get of an ONU-G instance the MIB lacks (instance 1 —
# ONU-G is instance 0 only) answered with a refusal — twice BEFORE the hand feed's MIB reset (fresh, then a signature the cycle
# has seen) and once AFTER it (fresh again: the reset empties the cycle's signature set — mutant det_fresh_never_reset, which
# survived every recorded session and the bare hand feed: none holds a refusal that recurs across a MIB reset; W833).
# Only api_xdiff's `hand` session: omcid_exec_diff's --hand (stock2 vs ours) keeps ox.hand_frames() unchanged.
HAND_DET = [(0x1011, 9, 256, 1, struct.pack(">H", 0x8000)), (0x1012, 9, 256, 1, struct.pack(">H", 0x8000)),
            (0x1013, 9, 256, 1, struct.pack(">H", 0x8000))]


def hand_det_frames(frames):
    """ox.hand_frames() with HAND_DET placed: the first two before its MIB reset (action 15 on ME 2), the third after the feed"""
    k = next(i for i, f in enumerate(frames) if f["act"] == 15 and f["cls"] == 2)
    det = [{"rec_seq": None, "tci": t, "act": a, "cls": c, "inst": i, "frame": ox.baseline(t, a, c, i, x)}
           for t, a, c, i, x in HAND_DET]
    if {f["tci"] for f in frames} & {d["tci"] for d in det}:
        broken("HAND_DET's TCIs collide with the hand feed's (a repeated TCI is a retransmission to the daemon)")
    return frames[:k] + det[:2] + frames[k:] + det[2:]


def mk_args(x, sess):
    a = types.SimpleNamespace(stock2=x.stock2, debug_level=3, mib=ox.DEFAULT_MIB, lct=True, ours_argv="stock2", strace=False,
                              start_timeout=180.0, frame_timeout=30.0, noreply_wait=3.0, max_silent=0, settle=1.0, quiet=4.0,
                              omcc=160, in_cap=0, ext_vlan_state=False, action_timeout=30000, term_timeout=60.0,
                              frame_quiet=0.3, image_ubus=x.image_root, host_cc="gcc", selftest_rc2="", start="auto",
                              feed="all", readback=False, mibcompare=False, then_reset=True, max_frames=x.max_frames,
                              no_snapshot=False, snapshot="", recording="", ours_mutant="",
                              model=os.path.join(TOP, "src", "omcid", "me_desc", "omcid751_me.json"),
                              trace_dec=os.path.join(TOP, "src", "trace", "trace_dec.c"))
    return a


def template_of(syslog, stock2):
    """the template the tester's unit used: its syslog's last `Use OMCI mib file: <name>` (else the default)"""
    t = None
    if os.path.isfile(syslog):
        for l in open(syslog, errors="replace"):
            m = re.search(r"Use OMCI mib file: (?:\S*/)?(\S+\.ini)", l)
            if m:
                t = m.group(1)
    if t and os.path.isfile(os.path.join(stock2, "etc/mibs", t)):
        return t
    return ox.DEFAULT_MIB


def frames_of(a, sess, work, stock2):
    """the feed of one corpus session (the encoder; the live unit: --from-mib + its raw dump); then-reset appended"""
    ox.ME_MODEL = a.model
    ox.TT = ox.TraceTable(a.trace_dec)
    if sess == "hand":
        frames = hand_det_frames(ox.hand_frames())
        return frames + ox.then_reset_frames(frames)
    if sess == "live":
        mibj = os.path.join(LIVE_DIR, "live_mib.json")
        raw = os.path.join(LIVE_DIR, "live_raw_nomask.txt")
        if not (os.path.isfile(mibj) and os.path.isfile(raw)):
            return None
        import mib2rec
        synth = os.path.join(work, "from_mib.recording.txt")
        if mib2rec.main([mibj, synth, "--trace-dec", a.trace_dec]) != 0:
            return None
        comb = os.path.join(work, "from_mib+recording.txt")
        with open(comb, "w") as f:
            f.write(open(synth).read())
            f.write(open(raw, errors="replace").read())
        a.recording, a.snapshot, a.start = comb, mibj, "first"
        try:
            doc = json.load(open(mibj))
            t = (doc.get("mib") or doc).get("template") if isinstance(doc, dict) else None
            if isinstance(t, dict):
                t = t.get("file") or t.get("name")
            if isinstance(t, str) and os.path.isfile(os.path.join(stock2, "etc/mibs", os.path.basename(t))):
                a.mib = os.path.basename(t)
        except (ValueError, OSError):
            pass
    else:
        d = os.path.join(TL, sess)
        a.recording = os.path.join(d, "run-omci_trace.scrubbed.txt")
        if not os.path.isfile(a.recording):
            return None
        a.mib = template_of(os.path.join(d, "run-syslog.scrubbed.txt"), stock2)
    recs = ox.parse_recording(a.recording)
    frames, _skipped, _meta = ox.frames_from_encoder(a, recs, work)
    return frames


def recording_path(root):
    """omcid's log (TASKS #632 N2.6), else a version-2 ring (an omcid before N2.6)"""
    return omci_log.recording_of(root.p(""))


def read_ring(root):
    """the recording's records in order: [(n, dir, flags, len, msg)] — msg the WHOLE message from omcid's log (TASKS #632
    N2.6), the 48 recorded bytes from a version-2 ring"""
    rg = omci_log.read_recording(recording_path(root))
    if rg is None:
        return []
    return [(r["seq"] - 1, r["dir"], r["flags"] & ~0x01, r["len"], r.get("full", r["msg"])) for r in rg[1]
            if r["seq"] == r["want_seq"]]


def run_session(x, a, build, work, frames, tag, per_frame=None, at_end=None, carry=None):
    """one daemon (OURS) on the feed; per_frame(live, k) after each frame; at_end(live) once the feed is over and the
    daemon idles; carry = {path in the chroot: a file to place there before the start} (the restart check); returns
    (result, live)"""
    box = {}

    def prep(root):
        for rel, src in (carry or {}).items():
            os.makedirs(os.path.dirname(root.p(rel)), exist_ok=True)
            shutil.copyfile(src, root.p(rel))
        # (TASKS #632 W832: no stats page to lay out — omcid counts in its own memory; omci_stats.json is its document)
        if IDENT_UCI.get("on"):         # N1.4 identmatrix: the UCI start's template + the case's identity options
            ox.uci_set(root.p("etc/config/gpon"), "onu", "mib_file", IDENT_UCI["mib"])
            for k, v in IDENT_UCI["opts"].items():
                ox.uci_set(root.p("etc/config/gpon"), "onu", k, v)

    def sl(s):
        if s != SENT:
            return time.sleep(s)
        lv = box.get("live")
        if lv and at_end:
            at_end(lv)
            lv.trim(0)
    steps = []
    if per_frame:
        def mk(k):
            def fn(root, pr, res):
                lv = box.setdefault("live", Live(root, pr, work, tag))
                lv.k = len(frames)
                per_frame(lv, k)
                lv.trim()
            return fn
        steps = [(k, mk(k)) for k in range(len(frames))]
    else:
        def first(root, pr, res):
            box.setdefault("live", Live(root, pr, work, tag))
        steps = [(0, first)] if frames else []
    a.settle = SENT
    saved = ox.time
    ox.time = types.SimpleNamespace(sleep=sl, time=time.time, monotonic=time.monotonic)
    try:
        root, res = ox.session(a, build, work, frames, tag, ours=x.ours, prep=prep, steps=steps)
    finally:
        ox.time = saved
    if not res.get("loop"):
        broken("%s: OUR omcid never reached its loop (exit %s, init_failed %s)" % (tag, res.get("exit"), res.get("init_failed")))
    lv = box.get("live")
    if lv and lv.c:
        lv.c.close()
    return res, lv


# ============================================================================================ A2 (i) / (ii)
def dump_all(lv, max_bytes=None, classes=None, values=True, restart=3, mask=False):   # mask: send the pre-W815 argument
    """mib.dump to the end: (pages, [ME], {class: meta}) — restarted (at most `restart` times) on "changed" """
    for _try in range(restart + 1):
        pages, mes, meta, cur = [], [], {}, None
        while True:
            args = {"mask_secret": True} if mask else {}
            if max_bytes:
                args["max_bytes"] = max_bytes
            if classes:
                args["classes"] = classes
            if not values:
                args["values"] = False
            if cur:
                args["cursor"] = cur
            r = lv.call("mib.dump", args)
            if not r or r.get("ok") is not True:
                if r and r.get("error") == "changed":
                    break
                return None, None, r
            pages.append(r)
            mes += r.get("mes", [])
            meta.update(r.get("classes", {}))
            cur = r.get("next")
            if not cur:
                return pages, mes, meta
    return None, None, {"error": "changed %d times" % (restart + 1)}


# the values the comparison does not hold equal, DECLARED (DESIGN_N1 §4 A2: "normalises only what the design declares"):
# ONU2-G (257) attribute 10, SysUpTime — a clock in 10-ms units that moves between two reads of the same ME (the exec-diff
# harness's own VOLATILE row, its README "Phase 1 comparison"); both sides must still hold 4 bytes there
VOLATILE = {(257, 10)}


def vol_norm(cls, n, v):
    if (cls, int(n)) in VOLATILE and isinstance(v, str) and len(v) == 8:
        return "<4 volatile bytes>"
    return v


def mes_norm(mes):
    return [dict(m, attrs={n: dict(v, raw=vol_norm(m["class"], n, v.get("raw"))) if "raw" in v else v
                           for n, v in m.get("attrs", {}).items()}) for m in mes]


def cmp_me(meg, me, meta, where):
    """one meg reply (parsed) vs one mib.dump ME (+ its class meta): every field meg prints"""
    diffs = []
    cm = meta.get(str(me["class"]), {})
    if meg.get("class") != me["class"] or meg.get("inst") != me["inst"]:
        diffs.append("ME %s/%s vs %s/%s" % (meg.get("class"), meg.get("inst"), me["class"], me["inst"]))
        return diffs
    if meg["name"] != cm.get("name"):
        diffs.append("class name %r vs %r" % (meg["name"], cm.get("name")))
    if meg["upload"] != me.get("upload"):
        diffs.append("upload %r vs %r" % (meg["upload"], me.get("upload")))
    if meg["alarms"] != me.get("alarms"):
        diffs.append("alarms %r vs %r" % (meg["alarms"], me.get("alarms")))
    attrs = me.get("attrs", {})
    ma = {str(x["n"]): x for x in cm.get("attrs", [])}
    if sorted(map(str, meg["attrs"])) != sorted(attrs) or sorted(attrs) != sorted(ma):
        diffs.append("attribute set meg %s dump %s meta %s" % (sorted(meg["attrs"]), sorted(attrs), sorted(ma)))
        return diffs
    for n, a in meg["attrs"].items():
        v, m = attrs[str(n)], ma[str(n)]
        for f in ("name", "size", "fmt", "props"):
            if a[f] != m[f]:
                diffs.append("attr %d %s %r vs %r" % (n, f, a[f], m[f]))
        for f in ("raw", "rows", "error"):
            if vol_norm(me["class"], n, a.get(f)) != vol_norm(me["class"], n, v.get(f)):
                diffs.append("attr %d %s %r vs %r" % (n, f, a.get(f), v.get(f)))
    return ["%s %d/%d: %s" % (where, me["class"], me["inst"], d) for d in diffs]


# THE per-attribute credential rule, omio.h omio_secret_attr compiled (src/mib/test/mib_test.py omio_secret_set: the copy-free
# reference mib_test's `secret set` holds every copy to) — here only to name the attributes that must be IN CLEAR (D38)
_SECRET = []


def secret_rule():
    if not _SECRET:
        sys.path.insert(0, os.path.join(TOP, "src", "mib", "test"))
        import mib_test  # noqa: E402
        ref = mib_test.omio_secret_set()
        _SECRET.append(ref["s"] if ref else None)
    return _SECRET[0]


def d38_clear(lv, where, mes_plain):
    """D38 (W815) on the REAL daemon's blobmsg path: every attribute omio.h's credential rule names carries its bytes in the
    plain dump, NO attribute carries a "secret" / "masked" member, and a dump asked with the pre-W815 argument
    {mask_secret: true} equals the plain one (ignored: nothing on the unit masks). The control: the rule named attributes
    that HAD bytes (a vacuous pass otherwise). Reverses W813's d12 mask check (which held the masked dump to the rule)."""
    rule = secret_rule()
    if rule is None:
        return ["%s: BROKEN PROBE: omio.h's rule could not be compiled (mib_test.omio_secret_set)" % where]
    _p, mes_m, meta_m = dump_all(lv, mask=True)
    if mes_m is None:
        return ["%s: mib.dump {mask_secret} failed %r" % (where, meta_m)]
    diffs, clear = [], 0
    if [(m["class"], m["inst"]) for m in mes_m] != [(m["class"], m["inst"]) for m in mes_plain]:
        return ["%s: the {mask_secret} dump holds other MEs than the plain one" % where]
    for mp, mm in zip(mes_plain, mes_m):
        for n, v in mp.get("attrs", {}).items():
            w = mm.get("attrs", {}).get(n) or {}
            for x, which in ((v, "plain"), (w, "mask_secret")):
                if "secret" in x or "masked" in x:
                    diffs.append("%s %d/%d/%s: a %s / masked mark in the %s dump (D38: none inside the unit)" % (
                        where, mp["class"], mp["inst"], n, "secret" if "secret" in x else "masked", which))
            if vol_norm(mp["class"], n, v.get("raw")) != vol_norm(mp["class"], n, w.get("raw")) or v.get("rows") != w.get("rows"):
                diffs.append("%s %d/%d/%s: the {mask_secret} dump differs (the argument must be ignored)" % (
                    where, mp["class"], mp["inst"], n))
            if (mp["class"], int(n)) in rule:
                if v.get("raw") or v.get("rows"):
                    clear += 1
                elif "error" not in v:
                    diffs.append("%s %d/%d/%s: the rule's credential carries no bytes (D38: in clear)" % (
                        where, mp["class"], mp["inst"], n))
    if not clear:
        diffs.append("%s: VACUOUS: no credential attribute with bytes in the dump" % where)
    NOTES.append("%s: d38 clear: %d credential attribute(s) in clear" % (where, clear))
    return diffs


def equiv_dump(lv, where):
    """A2 (i): md + meg of every ME == mib.dump (one call, and a 4096-byte paging); returns (compared MEs, diffs)"""
    diffs = []
    s0 = lv.call("mib.state")
    pages1, mes1, meta1 = dump_all(lv)
    if pages1 is None:
        return 0, ["%s: mib.dump failed %r" % (where, meta1)]
    md = lv.pipe("md\n")
    rows, found = parse_md(md)
    megs = split_megs(lv.pipe("".join("meg %d %d\n" % (r[0], r[1]) for r in rows)))
    pagesN, mesN, metaN = dump_all(lv, max_bytes=4096)
    s1 = lv.call("mib.state")
    if (s0.get("gen"), s0.get("seq")) != (s1.get("gen"), s1.get("seq")):
        return 0, ["%s: the MIB moved during the comparison (%s -> %s): not compared" % (where, s0, s1)]
    if len(pages1) != 1:
        diffs.append("%s: the default page did not hold the whole MIB (%d pages)" % (where, len(pages1)))
    if found != len(mes1) or found != pages1[0].get("me_count"):
        diffs.append("%s: md Found %s vs dump %d MEs / me_count %s" % (where, found, len(mes1), pages1[0].get("me_count")))
    if [(r[0], r[1]) for r in rows] != [(m["class"], m["inst"]) for m in mes1]:
        diffs.append("%s: md order/set differs from mib.dump's" % where)
    for r, m in zip(rows, mes1):
        if r[2] != meta1.get(str(m["class"]), {}).get("name"):
            diffs.append("%s: md name %r vs %r" % (where, r[2], meta1.get(str(m["class"]), {}).get("name")))
        if r[3] != (m.get("upload") == "no"):
            diffs.append("%s: md hidden %s vs upload %r (%d/%d)" % (where, r[3], m.get("upload"), m["class"], m["inst"]))
    if len(megs) != len(mes1):
        diffs.append("%s: %d meg replies for %d MEs" % (where, len(megs), len(mes1)))
    for t, m in zip(megs, mes1):
        diffs += cmp_me(parse_meg(t), m, meta1, where)
    # the paged dump: the same MEs, byte for byte, and every page within its budget
    if mes_norm(mesN) != mes_norm(mes1):
        diffs.append("%s: the 4096-byte paging (%d pages) differs from the one-call dump" % (where, len(pagesN)))
    for k in metaN:
        if metaN[k] != meta1.get(k):
            diffs.append("%s: paged class meta %s differs" % (where, k))
    diffs += d38_clear(lv, where, mes1)
    return len(mes1), diffs


def equiv_attr(lv, where):
    """A2 (ii): meadg C I A (A = 1..16) == me.get {attrs: [1..16]} for every ME — value bytes and errorcodes"""
    diffs = []
    _p, mes, meta = dump_all(lv, values=False)
    if mes is None:
        return 0, ["%s: mib.dump failed" % where]
    req = "".join("meadg %d %d %d\n" % (m["class"], m["inst"], a) for m in mes for a in range(1, 17))
    lines = [l for l in lv.pipe(req).split("\n") if l]
    if len(lines) != 16 * len(mes):
        return 0, ["%s: %d meadg reply lines for %d" % (where, len(lines), 16 * len(mes))]
    n = 0
    for i, m in enumerate(mes):
        g = lv.call("me.get", {"class": m["class"], "inst": m["inst"], "attrs": list(range(1, 17))})
        if not g or not g.get("ok"):
            diffs.append("%s: me.get %d/%d failed %r" % (where, m["class"], m["inst"], g))
            continue
        tbl = {str(x["n"]) for x in meta.get(str(m["class"]), {}).get("attrs", []) if x["props"][6] == "T"}
        for a in range(1, 17):
            l = lines[16 * i + a - 1]
            e = re.match(r"^errorcode=(-?\d+)(?: attr_data=(.*))?$", l)
            ec, hx = int(e.group(1)), (e.group(2) or "").replace(" ", "")
            got = g.get("attrs", {}).get(str(a))
            ref = g.get("refused", {}).get(str(a))
            n += 1
            if ec == 0:
                if got is None:
                    diffs.append("%s %d/%d/%d: meadg 0, me.get %r" % (where, m["class"], m["inst"], a, ref))
                elif str(a) in tbl:
                    continue                    # a table: meadg prints the stored row-sized bytes, me.get the rows (declared)
                elif vol_norm(m["class"], a, got.get("raw")) != vol_norm(m["class"], a, hx):
                    diffs.append("%s %d/%d/%d: meadg %s me.get %s" % (where, m["class"], m["inst"], a, hx, got.get("raw")))
            elif not ref or ref.get("errorcode") != ec:
                diffs.append("%s %d/%d/%d: meadg errorcode %d, me.get %r" % (where, m["class"], m["inst"], a, ec, got or ref))
    return n, diffs


def cli_cross(lv, where):
    """R6: one reply through the image's `ubus` CLI == the wire client's (JSON vs blobmsg decode); the volatile clock
    fields (mono_ms / quiet_ms) excluded"""
    out = []
    for method, data in (("mib.state", {}), ("me.get", {"class": 256, "inst": 0}), ("mib.dump", {"classes": [2, 256]}),
                         ("services", {}), ("tv", {}), ("olt_asked", {}), ("profile_export", {})):
        rc, js, err = lv.ubus_cli(method, data)
        w = lv.call(method, data)
        strip = lambda d: json.loads(re.sub(r'"(quiet_ms|mono_ms|last_mono_ms)": \d+', '"\\1": 0', json.dumps(d)))
        if rc != 0 or js is None or strip(js) != strip(w):
            out.append("%s: %s through the image's ubus CLI (rc %s, %s) differs from the wire client's" % (where, method, rc,
                                                                                                         err.strip()))
    return out


# TASKS #672 (W970 §2.2): the Service Map document — `ubus call omcid services` and /var/run/omci-ng/service_map.json. The schema
# as the plan fixes it; null is "not known / not compiled yet" for every scalar but the ones named NONNULL. One checker for the
# daemon's answer (services_doc), the hand-written fixture omci-utils-ng/tests/fixtures/service_map/*.json and the selftest's
# mutants; Part 3 (the readers) may move it next to the status schema's checks. A top-level member whose name starts with "_" is
# not the schema's (a fixture's provenance, "_source"); the daemon writes none.
def _sm_top():
    """the Service Map's top-level members, from the status schema itself (tools.service_map): this list was kept by hand and fell
    behind the producer twice (W1147: untagged, service_check; 2026-12-03: not_run, not_run_more, since W1439)"""
    f = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../src/common/status_schema_v1.json")
    top = tuple((json.load(open(f)).get("tools") or {}).get("service_map") or ())
    if "services" not in top or "router_point" not in top:
        print("api_xdiff: BROKEN PROBE: the status schema names no Service Map (tools.service_map) in %s" % f, flush=True)
        sys.exit(2)
    return top


SM_TOP = _sm_top()
SM_SERVICE = ("id", "bridge", "ani", "gems", "gem_ports", "mc", "us", "ds", "stacked", "role", "delivered", "why", "rules",
              "absent_uni", "igmp")      # W995: absent_uni (bool) and igmp (null unless multicast) on every service; W1451 QQ2: stacked
SM_LOCAL = ("untag", "tvlan", "mgmt_vid", "mgmt_delivered", "mgmt_placed", "mgmt_why", "mgmt_reason", "refused")   # W1010: + the
# last four (mgmt_reason: TASKS #732)
# W1010: untag / tvlan[] carry where each stands (why) and whether a service carries it (carried: yes / no / unknown / null);
# TASKS #732 (W1147): `reason` = why as a code, one of omcid_place.h's OMCID_PL_R_* (the one list: read from the header)
SM_LOCAL_ST = ("placed", "why", "reason", "carried")
SM_REASONS = frozenset(re.findall(r'^#define OMCID_PL_R_\w+\s+"(\w+)"', open(os.path.join(TOP, "src", "omcid", "omcid_place.h")).read(),
                                  re.M))
SM_CARRIED = (None, "yes", "no", "unknown")
SM_SHAPES = {"router_point": ("class", "inst"), "lan": ("bridge", "port", "rule"), "ani": ("me47", "port_num", "class", "inst"),
             "us": ("router_vid", "olt_vid", "pcp"), "ds": ("olt_vid", "router_vid"),
             "stacked": ("router_outer", "olt_outer", "inner", "tpid"),   # W1451 QQ2: a service's two-tag forms
             "overlay": ("op", "class", "inst", "attr", "rule", "note"), "conflicts": ("rule", "text"),
             "unknown": ("class", "inst", "field", "raw"),
             # W979: what the OLT provisioned per GEM port of a service; the Alloc-ID'd T-CONTs outside every service
             "gem_ports": ("id", "ctp", "direction", "tcont", "pbits", "queue", "rate_up", "rate_down"),
             "tconts": ("inst", "alloc_id", "gems"),
             # W995: a multicast service's subscriber (ME 310) and profile (ME 309 / 65531)
             "igmp": ("subscriber", "profile", "version", "us_ctrl", "ds_ctrl", "groups")}
# a VID of us[] / ds[] (STATUS_SCHEMA §39): an int, "untagged" (W986: the OLT side too), "any" (W995: a multicast flow / a join
# as the router sent it) or null (not established)
SM_VID_WORDS = ("untagged", "any")
# W998 (G10): us[].ethertype, present only when the row filters on an Ethertype (G.988 9.3.13 codes 1-5 by name — 5 = EAPOL, TASKS #703 — any other
# as "code N")
SM_ETHERTYPES = ("ipv4", "pppoe", "arp", "ipv6", "eapol")


def service_map_problems(doc):
    """the §2.2 schema's problems in one Service Map document ([] = valid): every member present, nothing else at the top,
    the lists lists of objects carrying their members, the enumerations (delivered, overlay op) and the integer members"""
    out = []
    isint = lambda v: isinstance(v, int) and not isinstance(v, bool)
    intn = lambda v: v is None or isint(v)

    def members(obj, keys, where):
        if not isinstance(obj, dict):
            out.append("%s: not an object" % where)
            return False
        miss = [k for k in keys if k not in obj]
        if miss:
            out.append("%s: missing %s" % (where, ", ".join(miss)))
        return not miss

    def rows(v, key, where):
        if not isinstance(v, list):
            out.append("%s: not a list" % where)
            return []
        return [r for i, r in enumerate(v) if members(r, SM_SHAPES[key], "%s[%d]" % (where, i))]

    if not members(doc, SM_TOP, "document"):
        return out
    extra = sorted(k for k in set(doc) - set(SM_TOP) if not k.startswith("_"))   # "_source": a hand-written fixture's provenance
    if extra:
        out.append("document: members outside the schema: %s" % ", ".join(extra))
    if doc["tool"] != "service_map" or doc["v"] != 1:
        out.append("document: tool %r v %r (want service_map, 1)" % (doc["tool"], doc["v"]))
    for k in ("mib_gen", "compiled_ms", "pid", "updated_s"):
        if not intn(doc[k]):
            out.append("%s: %r is not an integer or null" % (k, doc[k]))
    for k in ("router_point", "lan"):
        if doc[k] is not None and members(doc[k], SM_SHAPES[k], k):
            bad = [m for m in SM_SHAPES[k] if m != "rule" and not intn(doc[k][m])]
            if bad:
                out.append("%s: %s not an integer" % (k, ", ".join(bad)))
    svcs = doc["services"] if isinstance(doc["services"], list) else []
    if not isinstance(doc["services"], list):
        out.append("services: not a list")
    ids = set()
    for i, sv in enumerate(svcs):
        w = "services[%d]" % i
        if not members(sv, SM_SERVICE, w):
            continue
        if not isinstance(sv["id"], str) or not sv["id"] or sv["id"] in ids:
            out.append("%s: id %r empty, not a string or repeated" % (w, sv["id"]))
        ids.add(sv["id"])
        if sv["delivered"] not in ("yes", "no", "unknown"):
            out.append("%s: delivered %r (yes / no / unknown)" % (w, sv["delivered"]))
        if not isinstance(sv["mc"], bool):
            out.append("%s: mc %r is not a boolean" % (w, sv["mc"]))
        if not isinstance(sv["gems"], list) or not all(isint(g) for g in sv["gems"]):
            out.append("%s: gems is not a list of integers" % w)
        if not isinstance(sv["rules"], list) or not all(isinstance(r, str) for r in sv["rules"]):
            out.append("%s: rules is not a list of names" % w)
        if sv["ani"] is not None:
            members(sv["ani"], SM_SHAPES["ani"], w + ".ani")
        gps = rows(sv["gem_ports"], "gem_ports", w + ".gem_ports")
        if [g.get("id") for g in gps] != sv["gems"]:
            out.append("%s: gem_ports ids %s are not gems %s" % (w, [g.get("id") for g in gps], sv["gems"]))
        for g in gps:
            if g["direction"] not in ("up", "down", "both", None):
                out.append("%s.gem_ports: direction %r (up / down / both / null)" % (w, g["direction"]))
            if g["tcont"] is not None and members(g["tcont"], ("inst", "alloc_id"), w + ".gem_ports.tcont") and \
                    not (isint(g["tcont"]["inst"]) and intn(g["tcont"]["alloc_id"])):
                out.append("%s.gem_ports.tcont: %r" % (w, g["tcont"]))
            if g["pbits"] is not None and not (isinstance(g["pbits"], list) and all(isint(p) and 0 <= p <= 7 for p in g["pbits"])):
                out.append("%s.gem_ports: pbits %r" % (w, g["pbits"]))
            if g["queue"] is not None:
                members(g["queue"], ("inst", "priority", "weight", "policy"), w + ".gem_ports.queue")
            for k in ("rate_up", "rate_down"):
                if g[k] is not None and members(g[k], ("cir", "pir"), "%s.gem_ports.%s" % (w, k)) and \
                        not (isint(g[k]["cir"]) and isint(g[k]["pir"])):
                    out.append("%s.gem_ports.%s: %r" % (w, k, g[k]))
        vid = lambda v: v in SM_VID_WORDS or intn(v)
        for r in rows(sv["us"], "us", w + ".us"):
            if not vid(r["router_vid"]) or not vid(r["olt_vid"]):
                out.append("%s.us: router_vid %r / olt_vid %r" % (w, r["router_vid"], r["olt_vid"]))
            if "ethertype" in r and not (r["ethertype"] in SM_ETHERTYPES or
                                         (isinstance(r["ethertype"], str) and re.match(r"code [0-9]+$", r["ethertype"]))):
                out.append("%s.us: ethertype %r" % (w, r["ethertype"]))
            extra = sorted(set(r) - set(SM_SHAPES["us"]) - {"ethertype"})
            if extra:
                out.append("%s.us: members outside the schema: %s" % (w, ", ".join(extra)))
        for r in rows(sv["ds"], "ds", w + ".ds"):
            if not vid(r["olt_vid"]) or not vid(r["router_vid"]):
                out.append("%s.ds: olt_vid %r / router_vid %r" % (w, r["olt_vid"], r["router_vid"]))
        for r in rows(sv["stacked"], "stacked", w + ".stacked"):
            # W1451 QQ3: olt_outer null = the owner's outer tag (tvlan S.V:V) — then the router's outer and the inner are VIDs
            if not intn(r["router_outer"]) or not intn(r["olt_outer"]) or not (r["inner"] == "any" or isint(r["inner"])) or \
                    not intn(r["tpid"]) or \
                    (r["olt_outer"] is None and not (isint(r["router_outer"]) and isint(r["inner"]))):
                out.append("%s.stacked: %r" % (w, r))
        if not isinstance(sv["absent_uni"], bool):
            out.append("%s: absent_uni %r is not a boolean" % (w, sv["absent_uni"]))
        if sv["igmp"] is not None:
            if not sv["mc"]:
                out.append("%s: igmp on a service that is not multicast" % w)
            if members(sv["igmp"], SM_SHAPES["igmp"], w + ".igmp"):
                g = sv["igmp"]
                bad = [k for k in ("subscriber", "version", "us_ctrl", "ds_ctrl") if not intn(g[k])] + \
                    ([] if isint(g["groups"]) else ["groups"])
                if g["profile"] is not None and not (members(g["profile"], ("class", "inst"), w + ".igmp.profile") and
                                                     isint(g["profile"]["class"]) and isint(g["profile"]["inst"])):
                    bad.append("profile")
                if bad:
                    out.append("%s.igmp: %s not an integer" % (w, ", ".join(bad)))
        elif sv["mc"]:
            out.append("%s: a multicast service without igmp" % w)
    for t in rows(doc["tconts"], "tconts", "tconts"):
        if not (isint(t["inst"]) and isint(t["alloc_id"]) and isinstance(t["gems"], list) and all(isint(g) for g in t["gems"])):
            out.append("tconts: %r" % t)
    if members(doc["local"], SM_LOCAL, "local"):
        loc = doc["local"]
        if not isinstance(loc["tvlan"], list):
            out.append("local.tvlan: not a list")
        sts = ([("local.untag", loc["untag"])] if loc["untag"] is not None else []) + \
              [("local.tvlan[%d]" % i, t) for i, t in enumerate(loc["tvlan"] if isinstance(loc["tvlan"], list) else [])]
        for w, t in sts:
            if members(t, SM_LOCAL_ST, w) and (t["carried"] not in SM_CARRIED or (t["carried"] is not None and not t["placed"])):
                out.append("%s: carried %r with placed %r (yes / no / unknown only when placed, else null)" % (w, t["carried"],
                                                                                                          t["placed"]))
            if isinstance(t, dict) and "reason" in t and (t["reason"] is None) != (not t.get("why")) or \
                    isinstance(t, dict) and t.get("reason") is not None and t["reason"] not in SM_REASONS:
                out.append("%s: reason %r with why %r (a code of omcid_place.h's when why is set, else null)" % (w, t.get("reason"),
                                                                                                             t.get("why")))
        if "mgmt_reason" in loc and ((loc["mgmt_reason"] is None) != (not loc.get("mgmt_why")) or
                                     loc["mgmt_reason"] is not None and loc["mgmt_reason"] not in SM_REASONS):
            out.append("local.mgmt_reason %r with mgmt_why %r" % (loc["mgmt_reason"], loc.get("mgmt_why")))
        if not isinstance(loc["refused"], list) or not all(isinstance(r, dict) and "option" in r and "why" in r
                                                           for r in loc["refused"]):
            out.append("local.refused: not a list of {option, text, why}")
    for r in rows(doc["overlay"], "overlay", "overlay"):
        if r["op"] not in ("attr", "row", "local"):
            out.append("overlay: op %r (attr / row / local)" % r["op"])
    rows(doc["conflicts"], "conflicts", "conflicts")
    rows(doc["unknown"], "unknown", "unknown")
    return out


def services_doc(lv, where):
    """TASKS #672 (W970 §2.2): `services` answers ONE schema-valid Service Map document (service_map_problems), twice the same
    with no frame between (a read never computes: the compile runs on the OLT's quiet second and on intent_set)"""
    a, b = lv.call("services"), lv.call("services")
    if not isinstance(a, dict):
        return ["%s: services answered %r" % (where, a)]
    out = ["%s: services: %s" % (where, p) for p in service_map_problems(a)]
    if a != b:
        out.append("%s: services answered two different documents back to back" % where)
    return out


def tv_doc(lv, where):
    """W1150: `tv` answers ONE document valid for the status schema's tool `tv` (status_check.validate_doc), whose `present` and
    services are the Service Map's multicast services (role multicast), by id; and the file omcid wrote is the same shape"""
    a = lv.call("tv")
    if not isinstance(a, dict):
        return ["%s: tv answered %r" % (where, a)]
    out = ["%s: tv: %s" % (where, p) for p in status_check.validate_doc(a, "tv")]
    sm = lv.call("services")
    if isinstance(sm, dict) and isinstance(sm.get("services"), list) and sm.get("mib_gen") is not None:
        want = sorted(x.get("id") for x in sm["services"] if x.get("mc") and x.get("role") == "multicast")
        got = sorted(x.get("service") for x in a.get("services") or [])
        if a.get("present") is not (len(want) > 0) or got != want[:4]:
            out.append("%s: tv: present %r / services %r, the Service Map's multicast services %r" % (where, a.get("present"), got,
                                                                                                    want))
    return out


def olt_asked_doc(lv, where):
    """W1158 (TASKS #738): `olt_asked` answers the section of a document valid for the status schema's tool `olt_asked` (the method's
    members wrapped in the envelope), twice the same with no frame between, its totals summing to `requests`, and at least one OLT
    request recorded (the session fed them); /var/run/omci-ng/olt_asked.json, when written, is valid too"""
    a, b = lv.call("olt_asked"), lv.call("olt_asked")
    if not isinstance(a, dict):
        return ["%s: olt_asked answered %r" % (where, a)]
    env = {"schema": "omci-ng/1", "tool": "olt_asked", "version": "omci-utils-ng omcid 1", "pid": 1, "olt_asked": a,
           "uptime_s": 0, "updated_s": 0}
    out = ["%s: olt_asked: %s" % (where, p) for p in status_check.validate_doc(env, "olt_asked")]
    if a != b:
        out.append("%s: olt_asked answered two different records back to back" % where)
    tot = a.get("totals") if isinstance(a.get("totals"), dict) else {}
    if not a.get("requests") or sum(v for v in tot.values() if isinstance(v, int)) != a.get("requests"):
        out.append("%s: olt_asked: requests %r, totals %r" % (where, a.get("requests"), tot))
    f = os.path.join(lv.root.R, "var/run/omci-ng/olt_asked.json")
    if os.path.isfile(f):
        out += ["%s: olt_asked.json: %s" % (where, p) for p in status_check.validate_text(open(f).read(), "olt_asked", [])]
    return out


UNIT_KINDS = [(5, 4, 20), (5, 5, 20), (6, 3, 8), (6, 4, 14), (6, 5, 4), (6, 9, 20)]   # (gpon_keys GKF_UCELL: class, attr, bytes)


def unit_cells_doc(lv, where):
    """W1446 ED3 (TASKS #871): `unit_cells` answers the card identity the editor shows — `kinds` exactly the six coordinate kinds at
    their widths, `cells` one row per kind of every cardholder / circuit pack the model in force presents ({class, instance, attr,
    size, from: module | shown, default: the model's bytes as 2 x size hex digits, unit: null or the unit's own value at the same
    width}), no coordinate twice, `set_aside` a list; twice the same with nothing between"""
    a, b = lv.call("unit_cells"), lv.call("unit_cells")
    if not isinstance(a, dict) or "_status" in a:
        return ["%s: unit_cells answered %r" % (where, a)]
    out = []
    if a != b:
        out.append("%s: unit_cells answered two different documents back to back" % where)
    kinds = [(k.get("class"), k.get("attr"), k.get("size")) for k in a.get("kinds") or [] if isinstance(k, dict)]
    if kinds != UNIT_KINDS:
        out.append("%s: unit_cells kinds %r, want %r" % (where, kinds, UNIT_KINDS))
    width = {(c, at): w for c, at, w in UNIT_KINDS}
    seen = set()
    hexrx = re.compile(r"^[0-9a-f]*$")
    if not isinstance(a.get("cells"), list) or not isinstance(a.get("set_aside"), list):
        return out + ["%s: unit_cells: cells %r / set_aside %r are not lists" % (where, type(a.get("cells")), type(a.get("set_aside")))]
    for c in a["cells"]:
        co = (c.get("class"), c.get("instance"), c.get("attr")) if isinstance(c, dict) else None
        w = width.get((co[0], co[2])) if co else None
        ok = (w is not None and c.get("size") == w and c.get("from") in ("module", "shown") and isinstance(c.get("default"), str) and
              len(c["default"]) == 2 * w and hexrx.match(c["default"]) and
              (c.get("unit") is None or (isinstance(c["unit"], str) and len(c["unit"]) == 2 * w and hexrx.match(c["unit"]))))
        if not ok or co in seen:
            out.append("%s: unit_cells: a cell that is no kind at its width, or named twice: %r" % (where, c))
        seen.add(co)
    return out


def profile_export_doc(lv, where, refused=None):
    """W1189 (package C2): `profile_export` answers the profile in force folded into ONE device entry the library's loader takes
    back — an object of exactly device, model, based_on, changes (library format 4: the device's entry and its model, the
    owner's switches of the family folded into the model — W1334 part O6b): the device named x_<…>, provisional, naming its model
    and the model's id that name, `based_on` the base the status document names (`persona.name`, `persona.base.key`), every
    change {field, from, to} or {field, row} — a scalar's `to` the value the status document presents for that field —; twice
    the same with nothing between. A start from the command line has no configuration to export: {ok: false, error: "refused", detail}. refused =
    what the caller's session must give (False: a UCI start — a refusal there is a failure; None: whichever the status document
    says). (That the entry round-trips to the key it was made from is the unit test's: omcid_test_resolve.c
    t_persona_resolve_export.)"""
    a, b = lv.call("profile_export"), lv.call("profile_export")
    if not isinstance(a, dict) or "_status" in a:
        return ["%s: profile_export answered %r" % (where, a)]
    out = []
    if a != b:
        out.append("%s: profile_export answered two different documents back to back" % where)
    st = lv.call("status")
    st = st if isinstance(st, dict) else {}
    if st.get("config") == "argv":
        if a.get("ok") is not False or a.get("error") != "refused" or not isinstance(a.get("detail"), str) or not a["detail"]:
            out.append("%s: profile_export of a command-line start is not refused with its reason: %r" % (where, a))
        if refused is False:
            out.append("%s: profile_export: the session is a command-line start (status.config argv), not the UCI start "
                       "the check needs" % where)
        return out
    if sorted(a) != ["based_on", "changes", "device", "model"]:
        return out + ["%s: profile_export is not one object of device, model, based_on, changes: %s" % (where, sorted(a))]
    dev, mod, bo = a["device"], a["model"], a["based_on"]
    pe = st.get("persona") if isinstance(st.get("persona"), dict) else {}
    if not isinstance(dev, dict) or not str(dev.get("name", "")).startswith("x_") or dev.get("evidence") != "provisional" or \
            dev.get("model") != dev.get("name"):
        out.append("%s: profile_export: the device is not a provisional entry named x_<…> naming its model by that name: %r" % (
            where, {k: dev.get(k) for k in ("name", "evidence", "model")} if isinstance(dev, dict) else dev))
    if not isinstance(mod, dict) or not isinstance(dev, dict) or mod.get("id") != dev.get("name"):
        out.append("%s: profile_export: the model is not the device's (its id the device's name): %r" % (
            where, mod.get("id") if isinstance(mod, dict) else mod))
    if not isinstance(bo, dict) or sorted(bo) != ["key", "label", "name"] or bo.get("name") != pe.get("name") or \
            bo.get("key") != (pe.get("base") or {}).get("key"):
        out.append("%s: profile_export: based_on %r is not the base the status document names (%r, key %r)" % (
            where, bo, pe.get("name"), (pe.get("base") or {}).get("key")))
    # the value the status document shows in force: its persona's cells[] row of the field, in_force (W1334 part R3b; the
    # daemon under test is this tree's — a persona without cells[] is a finding, never an empty comparison)
    if not isinstance(pe.get("cells"), list):
        return out + ["%s: profile_export: the status document's persona holds no cells[] to compare the changes with" % where]
    shown = {r.get("id"): (r.get("in_force") or {}).get("value") for r in pe["cells"] if isinstance(r, dict)}
    for c in a["changes"] if isinstance(a["changes"], list) else [None]:
        if not isinstance(c, dict) or sorted(c) not in (["field", "from", "to"], ["field", "row"]):
            out.append("%s: profile_export: a change is neither {field, from, to} nor {field, row}: %r" % (where, c))
        elif "to" in c and c["field"] in shown and c["to"] != shown[c["field"]]:
            out.append("%s: profile_export: the change of %s goes to %r, the status document has %r in force" % (
                where, c["field"], c["to"], shown[c["field"]]))
    return out


def profile_resolve_doc(lv, where):
    """W1230 (the profile builder's preview): `profile_resolve {set}` on the REAL daemon, after the session — (i) an EMPTY draft is
    the profile in force: ok, same true, its persona's key == the status document's, nothing to re-register or apply; (ii) W1334
    §5.6 (part O5b; until then a draft of r683's gpon.onu.tm_option, an option no more): a draft of a NEW custom profile laid over
    the saved configuration — its own gpon.onu.persona naming it, a base, a cell list —: same false, the plan re-registers, the
    cell's change in the answer's owner.changes[] (W1419 P1), the answer's persona carries cells[] naming the custom profile, and
    checks[] one row per option and per list item ({uci, item, ok, why}: item null for a scalar); (iii) an option outside the
    identity -> {ok false, error refused, detail naming it}; a key of a custom profile the draft's (else the saved) persona does
    not name -> refused, naming it; no `set` -> the method's INVALID_ARGUMENT; (iv) the empty draft through the image's ubus CLI
    == the wire client's. A command-line start reads no configuration: refused with its reason"""
    out = []
    st = lv.call("status")
    st = st if isinstance(st, dict) else {}
    a = lv.call("profile_resolve", {"set": {}})
    if not isinstance(a, dict) or "_status" in a:
        return ["%s: profile_resolve answered %r" % (where, a)]
    if st.get("config") == "argv":
        if a.get("ok") is not False or a.get("error") != "refused" or not a.get("detail"):
            out.append("%s: profile_resolve of a command-line start is not refused with its reason: %r" % (where, a))
        return out
    pe = st.get("persona") if isinstance(st.get("persona"), dict) else {}
    if a.get("ok") is not True or a.get("same") is not True or (a.get("persona") or {}).get("key") != pe.get("key") or \
            a.get("plan") != {"reregister": [], "live": [], "refused": []}:
        out.append("%s: profile_resolve of an empty draft is not the profile in force (same, key %r vs %r, plan %r)" % (
            where, (a.get("persona") or {}).get("key"), pe.get("key"), a.get("plan")))
    draft = {"gpon.onu.persona": "u_xdiff", "gpon.u_xdiff.base": "generic", "gpon.u_xdiff.cell": ["256.4=2"]}
    b = lv.call("profile_resolve", {"set": draft})
    if not isinstance(b, dict) or b.get("ok") is not True:
        out.append("%s: profile_resolve of a custom profile's draft answered %r" % (where, b))
    else:
        chg = [c for c in (status_check.owner_of_doc(b) or {}).get("changes") or []
               if isinstance(c, dict) and c.get("uci") == "gpon.u_xdiff.cell"]
        bp = b.get("persona") if isinstance(b.get("persona"), dict) else {}
        want = [{"uci": "gpon.onu.persona", "item": None, "ok": True, "why": None},
                {"uci": "gpon.u_xdiff.base", "item": None, "ok": True, "why": None},
                {"uci": "gpon.u_xdiff.cell", "item": "256.4=2", "ok": True, "why": None}]
        if b.get("same") is not False or not (b.get("plan") or {}).get("reregister") or len(chg) != 1 or \
                b.get("checks") != want or not isinstance(bp.get("cells"), list) or not bp.get("cells") or \
                ((bp.get("base") or {}).get("profile") or {}).get("name") != "u_xdiff":
            out.append("%s: profile_resolve of a custom profile's draft: same %r, plan %r, change %r, checks %r, profile %r" % (
                where, b.get("same"), b.get("plan"), chg, b.get("checks"), (bp.get("base") or {}).get("profile")))
    c = lv.call("profile_resolve", {"set": {"gpon.onu.nSerial": "X"}})
    if not isinstance(c, dict) or c.get("ok") is not False or c.get("error") != "refused" or \
            "gpon.onu.nSerial" not in (c.get("detail") or ""):
        out.append("%s: profile_resolve of an option outside the identity is not refused naming it: %r" % (where, c))
    c = lv.call("profile_resolve", {"set": {"gpon.onu.persona": "u_xdiff", "gpon.u_other.cell": ["256.4=2"]}})
    if not isinstance(c, dict) or c.get("ok") is not False or c.get("error") != "refused" or \
            "gpon.u_other.cell" not in (c.get("detail") or ""):
        out.append("%s: profile_resolve of another custom profile's key is not refused naming it: %r" % (where, c))
    d = lv.call("profile_resolve", {})
    if not (isinstance(d, dict) and d.get("_status") == 2):
        out.append("%s: profile_resolve without set is not INVALID_ARGUMENT: %r" % (where, d))
    rc, js, err = lv.ubus_cli("profile_resolve", {"set": {}})
    if rc != 0 or js != a:
        out.append("%s: profile_resolve through the image's ubus CLI (rc %s, %s) differs from the wire client's" % (where, rc,
                                                                                                             err.strip()[:200]))
    return out


CLI_PAGE = 256 * 1024                    # src/common/omci_cli.h OMCI_CLI_PAGE


def cli_method_equiv(lv, where):
    """W914 (TASKS #658 D3: omcid has ONE transport): the method `cli` — stock2's command line, its FIFO pipe gone. (i) `md` through
    the wire client == through the image's `ubus` CLI (its JSON decoded) == through OUR omci_pipe run in the session's chroot (the
    front end: argv -> /bin/ubus -> the reply on stdout, rc 0); (ii) a request whose reply needs three pages (`md` repeated): each
    page's text at most OMCI_CLI_PAGE and `left` = what follows, the first page read through the image's CLI and the rest through
    the wire client with its ticket, joined == the request's whole text; (iii) a ticket nobody holds -> "gone"; no argument -> the
    method's INVALID_ARGUMENT"""
    out = []
    md = cli_xdiff.cli_call(lv.root.R, b"md\n", 300000)
    if not md or b"Found" not in md:
        return ["%s: cli: `md` gave no answer through the wire client" % where]
    rc, js, err = lv.ubus_cli("cli", {"line": "md\n"})
    if rc != 0 or not isinstance(js, dict) or js.get("ok") is not True or js.get("text", "").encode("utf-8") != md:
        out.append("%s: cli: `md` through the image's ubus CLI (rc %s, %s) differs from the wire client's" % (where, rc, err.strip()))
    r = cli_xdiff.run_client(lv.root.R, [os.path.join(TOP, "build/mips/omci_pipe"), "md"])
    if r != b"#rc 0\n" + md:
        out.append("%s: cli: OUR omci_pipe md in the chroot printed %r, not the method's text" % (where, r[:200]))
    k = (5 * CLI_PAGE) // (2 * len(md)) + 1               # > 2.5 pages: three pages
    rc, js, err = lv.ubus_cli("cli", {"line": "md\n" * k})
    if rc != 0 or not isinstance(js, dict) or not isinstance(js.get("more"), int):
        return out + ["%s: cli: %d x md through the image's ubus CLI gave no first page (rc %s, %s)" % (where, k, rc, err.strip())]
    pages, joined, left, ticket = 1, js["text"].encode("utf-8"), js.get("left"), js["more"]
    if len(joined) != CLI_PAGE or left != k * len(md) - CLI_PAGE:
        out.append("%s: cli: the first page holds %d bytes, left %s (want %d, %d)" % (where, len(joined), left, CLI_PAGE,
                                                                                     k * len(md) - CLI_PAGE))
    c = lv.client()
    while ticket is not None and pages < 16:
        st, rp = c.call("omcid", "cli", {"more": ticket}, timeout=300, raw=True)
        if st != 0 or not isinstance(rp, dict) or rp.get("ok") is not True:
            out.append("%s: cli: page %d (ticket %s) not answered: status %s, %r" % (where, pages + 1, ticket, st, rp))
            break
        pages += 1
        if len(rp.get("text", b"")) > CLI_PAGE:
            out.append("%s: cli: page %d holds %d bytes" % (where, pages, len(rp["text"])))
        joined += rp.get("text", b"")
        ticket = rp.get("more")
        if ticket is not None and rp.get("left") != k * len(md) - len(joined):
            out.append("%s: cli: page %d's left %s != %d" % (where, pages, rp.get("left"), k * len(md) - len(joined)))
    if joined != md * k or pages != 3:
        out.append("%s: cli: %d x md in %d page(s) joined (%d bytes) != the text (%d bytes)" % (where, k, pages, len(joined),
                                                                                              len(md) * k))
    st, rp = c.call("omcid", "cli", {"more": 0x7ffffff0}, timeout=60, raw=True)
    if st != 0 or not isinstance(rp, dict) or rp.get("error") != b"gone":
        out.append("%s: cli: a ticket nobody holds answered status %s %r, not gone" % (where, st, rp))
    st, rp = c.call("omcid", "cli", {}, timeout=60, raw=True)
    if st != 2:                                           # UBUS_STATUS_INVALID_ARGUMENT
        out.append("%s: cli: no argument answered status %s %r, not INVALID_ARGUMENT" % (where, st, rp))
    return out


# ========================================================================================= the property (R2)
def stable(mes, volatile):
    """the dump's content minus the volatile parts (attributes keyed class/n, and alarms), canonical"""
    out = []
    for m in mes:
        a = {n: v for n, v in m.get("attrs", {}).items() if (m["class"], n) not in volatile}
        out.append((m["class"], m["inst"], m.get("upload"), None if ("alarms", m["class"]) in volatile else m.get("alarms"),
                    json.dumps(a, sort_keys=True)))
    return out


def learn_volatile(mes_a, mes_b, volatile):
    ia = {(m["class"], m["inst"]): m for m in mes_a}
    for m in mes_b:
        o = ia.get((m["class"], m["inst"]))
        if not o:
            continue
        if o.get("alarms") != m.get("alarms"):
            volatile.add(("alarms", m["class"]))
        for n, v in m.get("attrs", {}).items():
            if o.get("attrs", {}).get(n) != v:
                volatile.add((m["class"], n))


class Property:
    """R2 (DESIGN_N1 §3.3): at every checkpoint the pair (gen, seq) and the dump; the same pair must never name two
    different MIBs. Volatile parts: what differs between two dumps taken back to back with NO frame between them (every
    VOL_EVERY-th checkpoint and at the end)."""
    VOL_EVERY = 25

    def __init__(self):
        self.points = []          # (k, gen, seq, mes)
        self.volatile = set()
        self.broken = []

    def at(self, lv, k):
        p, mes, _meta = dump_all(lv)
        st = lv.call("mib.state")
        if mes is None or not st or not st.get("ok"):
            self.broken.append(k)
            return
        p2 = p[0]
        if (p2["gen"], p2["seq"]) != (st["gen"], st["seq"]):
            self.broken.append(k)       # a frame cannot arrive between them: the loop answers both before the next
            return
        self.points.append((k, p2["gen"], p2["seq"], mes))
        if k % self.VOL_EVERY == 0:
            _p, mes2, _m = dump_all(lv)
            if mes2:
                learn_volatile(mes, mes2, self.volatile)

    def verdict(self):
        names, viol, moves, same_moves = {}, [], 0, 0
        prev = None
        for k, g, q, mes in self.points:
            h = hashlib.sha256(repr(stable(mes, self.volatile)).encode()).hexdigest()
            if (g, q) in names and names[(g, q)][1] != h:
                viol.append("(gen %d, seq %d) names two MIBs: checkpoint k%d and k%d" % (g, q, names[(g, q)][0], k))
            names.setdefault((g, q), (k, h))
            if prev and (g, q) != prev[0]:
                moves += 1
                same_moves += prev[1] == h
            prev = ((g, q), h)
        return {"checkpoints": len(self.points), "names": len(names), "violations": viol, "moves": moves,
                "moves_without_change": same_moves, "volatile": sorted(map(str, self.volatile)),
                "broken_checkpoints": self.broken}


# ================================================================================ N1.1 / N1.5: the document's facts
FACTS = {}


class Facts:
    """TASKS #632 N1.1 / N1.5 (DESIGN_N1 §2.5): omcid's facts — `status` (and omcid.json, the same renderer) session / mib_state /
    olt (+ N2.3's recipe_cycle) — against the SAME run's references: the feed (the OLT-G Sets it fed: what the in-process hook's
    datagram told omci_ngd until TASKS #632 N2.3), the MIB resets FED (TASKS #632 step 3: the stats page's counter until then —
    what omci_ngd copies into ngd.json `resets`, pon_watch's key until N1.5), `meadg 2 0 1` (pon_watch's MIB data sync until N1.5)
    and (step 3) the `omci` counts against the feed and the driver's send log. At every frame; at the end the document
    on disk (written at most once a second) == status's facts. Differences the design declares are counted EXPECTED: an extended
    (0x0B) OLT-G Set / MIB reset (R5)."""

    def __init__(self):
        self.olt = None            # the vendor id (hex) of the last baseline OLT-G Set fed that names it
        self.dg = {"olt_sets": 0, "olt_sets_ext": 0}
        self.points = 0
        self.diffs = []
        self.expected = []
        self.doc = None

    @staticmethod
    def olt_sets(frames):
        """[(index, extended, vendor hex)] of the OLT-G Sets in the feed whose mask names attribute 1"""
        out = []
        for j, f in enumerate(frames or []):
            fr = f.get("frame") or b""
            if len(fr) < 10 or (fr[2] & 0x1f) != 8 or not fr[2] & 0x40 or int.from_bytes(fr[4:6], "big") != 131:
                continue
            if fr[3] == 0x0A and len(fr) >= 14 and int.from_bytes(fr[8:10], "big") & 0x8000:
                out.append((j, False, fr[10:14].hex()))
            elif fr[3] == 0x0B and len(fr) >= 16 and int.from_bytes(fr[10:12], "big") & 0x8000:
                out.append((j, True, fr[12:16].hex()))
        return out

    @staticmethod
    def fed_resets(upto):
        """the MIB reset requests fed so far (class 2, action 15, AR, baseline or extended — as the stats page counted them)"""
        return sum(1 for f in upto if len(f.get("frame") or b"") >= 8 and f["frame"][3] in (0x0A, 0x0B) and f["frame"][2] & 0x40
                   and (f["frame"][2] & 0x1f) == 15 and int.from_bytes(f["frame"][4:6], "big") == 2)

    @staticmethod
    def fed_counts(upto):
        """(messages, requests) fed so far as omcid.json `omci` counts them: >= 8 bytes on device 0x0A / 0x0B, requests = AR only"""
        ms = [f["frame"] for f in upto if len(f.get("frame") or b"") >= 8 and f["frame"][3] in (0x0A, 0x0B)]
        return len(ms), sum(1 for m in ms if (m[2] >> 5) & 3 == 2)

    def at(self, lv, k, frames=None):
        # at "end": the session's feed AND every frame a check injected meanwhile (Live.extra: e.g. the recipe check's MIB reset)
        # — what omcid read; the stats page this compared with until TASKS #632 step 3 counted them all alike
        if not isinstance(k, int):
            frames = list(frames or []) + list(getattr(lv, "extra", []))
        upto0 = frames[:k + 1] if (frames is not None and isinstance(k, int)) else (frames or [])
        sets = self.olt_sets(upto0)
        base = [v for _j, e, v in sets if not e]
        self.olt = base[-1] if base else None
        self.dg = {"olt_sets": len(base), "olt_sets_ext": len(sets) - len(base)}
        st = lv.call("status")
        ms = lv.call("mib.state")
        if not st or "_status" in st or not ms or not ms.get("ok"):
            self.diffs.append("k%s: status / mib.state did not answer (%s)" % (k, st))
            return
        self.points += 1
        o, m = st.get("olt") or {}, st.get("mib_state") or {}
        upto = frames[:k + 1] if (frames is not None and isinstance(k, int)) else (frames or [])
        ext = any(len(f.get("frame") or b"") > 3 and f["frame"][3] == 0x0B for f in upto)
        want = self.olt
        if (o.get("vendor_id") if o.get("known") else None) != want:
            (self.expected if ext else self.diffs).append("k%s: status.olt %s, the feed's last OLT-G vendor id %s" %
                                                          (k, o.get("vendor_id") if o.get("known") else None, want))
        sr = self.fed_resets(upto)
        # TASKS #632 step 3 (W830): omcid's `omci` counts (the monitor's liveness signal) — every message fed, its requests, and
        # the answers the driver took (its send log: AK only)
        oc = st.get("omci")
        dn, rq = self.fed_counts(upto)
        ans = sum(1 for m in ox.tx_lines(lv.root) if len(m) >= 8 and m[3] in (0x0A, 0x0B) and (m[2] >> 5) & 3 == 1)
        if not isinstance(oc, dict) or oc.get("down") != dn or oc.get("requests") != rq or oc.get("answers") != ans or \
                oc.get("send_failed") != 0:
            self.diffs.append("k%s: status.omci %s, the feed's %d messages / %d requests, the driver's %d answers" % (k, oc, dn, rq, ans))
        # a MIB reset the OLT RETRANSMITTED (the same TCI as the frame before it: r605's #1074/#1077) is answered from omcid's
        # retransmission cache without running — the hook's page counts the request, omcid's resets.olt the resets it RAN
        retx = sum(1 for j, f in enumerate(upto) if j and f.get("act") == 15 and f.get("cls") == 2 and
                   f.get("tci") == upto[j - 1].get("tci"))
        got = (m.get("resets") or {}).get("olt")
        if got != sr:
            ok = sr is not None and got == sr - retx
            (self.expected if (ext or ok) else self.diffs).append(
                "k%s: mib_state.resets.olt %s, the MIB resets fed %s (%d of them retransmitted)" % (k, got, sr, retx))
        rep = lv.pipe("meadg 2 0 1\n")
        mm = re.match(r"errorcode=0 attr_data=([0-9a-fA-F ]+)", rep)
        ds = int(mm.group(1).replace(" ", ""), 16) if mm else None
        if m.get("data_sync") != ds or ms.get("data_sync") != ds:
            self.diffs.append("k%s: mib_state.data_sync %s / mib.state %s, meadg 2 0 1 %r" % (k, m.get("data_sync"),
                                                                                        ms.get("data_sync"), rep[:60]))
        if m.get("gen") != ms.get("gen") or m.get("me_count") != ms.get("me_count"):
            self.diffs.append("k%s: mib_state gen/me_count %s/%s, mib.state %s/%s" % (k, m.get("gen"), m.get("me_count"),
                                                                                    ms.get("gen"), ms.get("me_count")))

    def end(self, lv):
        """the document on disk catches up with status within its 1-s coalescing (read after 2.5 s of idle)"""
        time.sleep(2.5)
        st = lv.call("status")
        try:
            d = json.load(open(lv.root.p("var/run/omci-ng/omcid.json")))
        except (OSError, ValueError) as e:
            self.diffs.append("end: omcid.json unreadable: %s" % e)
            return
        sec = d.get("omcid") or {}
        keys = ("session", "mib_state", "olt", "omci", "detect")   # omci: step 3; detect: TASKS #632 N2.7
        self.doc = {k: sec.get(k) for k in keys}
        live = {k: st.get(k) for k in keys}
        if self.doc != live:
            self.diffs.append("end: omcid.json's facts %s != status's %s" % (json.dumps(self.doc), json.dumps(live)))

    def verdict(self):
        return {"checkpoints": self.points, "olt_sets": self.dg, "feed_olt": self.olt, "diffs": self.diffs,
                "expected": self.expected[:20], "expected_n": len(self.expected)}


# ===================================================================== N1.2+: the consumers on the REAL daemon
class ConsumerBox:
    """TASKS #632 N1.2+ (DESIGN_N1 §4 N1.2 (ii)): the consumer itself — omci_mib (mib.uc; omci_model, N1.3's, went with the
    service model, TASKS #672) — runs on the IMAGE's ucode in their own qemu chroot box beside the session's chroot: its ubusd socket
    (bound at /xrun) reaches OUR running omcid (W914: its pipe FIFOs are gone). W906 (after #658 W910, which made the API their
    only source): the shipped programs read the API; the oracle route (ORACLE_RUN_UC) reads the same MIB as text — through the
    REAL omci_pipe, since W914 the front end of omcid's `cli` method (the image's ubus CLI on /xrun's socket), one request per
    call — with the tests' parser, and the documents are compared."""
    def __init__(self, lv, work):
        self.lv = lv
        self.root = os.path.join(work, "consumer_box")
        if os.path.isdir(self.root):
            subprocess.run(["chmod", "-R", "u+w", self.root])
            shutil.rmtree(self.root)
        for d in ("lib", "bin", "sbin", "usr/lib", "usr/bin", "usr/share/omci-ng/assist", "opt/lantiq/bin", "tmp/pipe", "dev",
                  "proc", "xrun", "sbx/var/run/omci-ng", "var/run/ubus"):
            os.makedirs(os.path.join(self.root, d), exist_ok=True)
        # W914: the real omci_pipe calls the image's `ubus` CLI, whose socket is /var/run/ubus/ubus.sock — the session's, at /xrun
        os.symlink("/xrun/ubus.sock", os.path.join(self.root, "var/run/ubus/ubus.sock"))
        open(os.path.join(self.root, "dev/null"), "w").close()
        shutil.copy(os.path.join(IMAGE_ROOT, "usr/bin/ucode"), os.path.join(self.root, "usr/bin/ucode"))
        for x in ("timeout", "readlink"):                    # busybox applets the image keeps in /usr/bin
            os.symlink("../../bin/busybox", os.path.join(self.root, "usr/bin", x))
        lib = os.path.join(self.root, "usr/share/omci-ng/assist")
        # (#658 W910: omci_mib loads mem_admit.uc first — the tools' memory rule, one copy beside the assistant's)
        for src, dst in ((os.path.join(TOP, "src/mib/mib.uc"), "mib.uc"), (os.path.join(TOP, "src/mib/me751.json"), "me751.json"),
                         (os.path.join(TOP, "src/kb/kb.uc"), "kb.uc"), (os.path.join(TOP, "src/kb/kb.json"), "kb.json"),
                         (os.path.join(TOP, "src/assist/mem_admit.uc"), "mem_admit.uc")):
            if not os.path.isfile(src):
                broken("consumers: %s missing" % src)
            shutil.copy(src, os.path.join(lib, dst))
        # the oracle route's files (NOT installed on the unit): the tests' text parser, the API model, the driver
        os.makedirs(os.path.join(self.root, "tmp"), exist_ok=True)
        for src, dst in ((os.path.join(TOP, "src/mib/test/pipe_oracle.uc"), "tmp/pipe_oracle.uc"),
                         (os.path.join(TOP, "tools/fake_omcid_api.uc"), "tmp/fake_omcid_api.uc")):
            if not os.path.isfile(src):
                broken("consumers: %s missing" % src)
            shutil.copy(src, os.path.join(self.root, dst))
        open(os.path.join(self.root, "tmp/oracle_run.uc"), "w").write(ORACLE_RUN_UC)
        for src, dst in ((os.path.join(TOP, "src/mib/omci_mib.uc"), "usr/bin/omci_mib"),
                         (os.path.join(TOP, "build/mips/omci_pipe"), "opt/lantiq/bin/omci_pipe")):
            if not os.path.isfile(src):          # (W897: was a FileNotFoundError traceback from a fresh tree)
                broken("consumers: %s missing (make -C omci-utils-ng %s)" % (src, os.path.relpath(src, TOP)))
            shutil.copy(src, os.path.join(self.root, dst))
            os.chmod(os.path.join(self.root, dst), 0o755)

    def run(self, argv, timeout=600):
        # THE image box (tools/image_box.py, W929): the image's lib / bin / sbin / usr/lib read-only on this box root, the host's
        # /proc and /dev/null, the session's /var/run at /xrun (W914: no /tmp/pipe bind — OUR omcid serves no FIFO; omci_pipe
        # reaches it through /xrun's ubus socket); no PID namespace, exactly this environment, in this order
        try:
            b = image_box.ImageBox(IMAGE_ROOT, root=self.root, binds=("lib", "bin", "sbin", "usr/lib"), proc="host", pidns=False,
                                   passwd=False, fixed_urandom=False,
                                   extra_binds=[(os.path.join(self.lv.root.R, "var/run"), "/xrun")])
        except image_box.BoxBroken as e:
            broken("consumers: the image box: %s" % e)
        p = b.run(list(argv), timeout=timeout, env_exact=True,
                  env={"PATH": "/usr/sbin:/usr/bin:/sbin:/bin", "QEMU_CPU": "34Kf", "OMCI_PIPE_TOTAL_MS": "900000"})
        if p.returncode is None:
            raise subprocess.TimeoutExpired(argv, timeout, p.stdout, p.stderr)
        return p.returncode, p.stdout, p.stderr


# THE ORACLE ROUTE (W906, after #658 W910): OUR omcid's TEXT — md / meg through the real omci_pipe — read by the tests' parser
# (src/mib/test/pipe_oracle.uc) into a mib.dump, answered by the API model (tools/fake_omcid_api.uc) in this process to the SAME
# module the shipped program loads (mib.uc). What the text cannot carry comes from OUR omcid's API (/tmp/real.json, written by
# the harness just before): mib.state (gen, seq, quiet_ms, last_reset, …) and (r684 part MB2) mib.dump's class `layout` / `added`
# — whose layout each class is, which no text verb prints (pipe_oracle.uc `stated`)
ORACLE_RUN_UC = r"""'use strict';
const fs = require('fs');
const O = loadfile('/tmp/pipe_oracle.uc')();
const R = json(fs.readfile('/tmp/real.json'));
const d = O.dump({ pipe: '/opt/lantiq/bin/omci_pipe', stated: R.stated });
if (d.error) { print(sprintf('%J\n', { error: 'the oracle: ' + d.error })); exit(0); }
delete d.pipe_calls;
for (let k in ['gen', 'seq', 'data_sync', 'omcc']) d[k] = R.state[k];
const st = {};
for (let k, v in R.state) if (k != 'ok') st[k] = v;
fs.mkdir('/tmp/omcid');
fs.writefile('/tmp/omcid/state.json', sprintf('%J', { dump: d, mib_state: st }));
const A = loadfile('/tmp/fake_omcid_api.uc')()('/tmp/omcid');
const MIB = loadfile('/usr/share/omci-ng/assist/mib.uc')();
const r = MIB.produce({ cache: null, root: '/sbx', ubus: A.conn(), pid: 0 });
print(sprintf('%J\n', { mib: json(r.text), mes: length(d.mes) }));
"""

# the fields the two routes may differ in (STATUS_SCHEMA §17 / §18): the clocks, and how the API was walked (the real omcid's
# paging vs the API model's)
MIB_DECLARED = ("api_calls", "api_pages", "built_s", "build_ms", "phase_ms")


def consumer_norm(d, declared):
    d = json.loads(json.dumps(d))
    for k in ("pid", "uptime_s", "updated_s"):
        d.pop(k, None)
    s = d.get("mib", d)
    for k in declared:
        s.pop(k, None)
    for m in s.get("mes", []) if isinstance(s.get("mes"), list) else []:
        for (c, n) in VOLATILE:              # SysUpTime: a clock between the two reads (the harness's own VOLATILE row)
            if m.get("class") == c and str(n) in (m.get("attrs") or {}):
                a = m["attrs"][str(n)]
                for k in ("raw", "v"):
                    if k in a:
                        a[k] = "<volatile>"
    return d


def consumer_diff(x, y, path=""):
    if type(x) != type(y):
        return "%s: %r != %r" % (path, str(x)[:120], str(y)[:120])
    if isinstance(x, dict):
        for k in sorted(set(x) | set(y)):
            if k not in x or k not in y:
                return "%s.%s: only in the %s build" % (path, k, "oracle" if k in x else "API")
            d = consumer_diff(x[k], y[k], path + "." + str(k))
            if d:
                return d
        return None
    if isinstance(x, list):
        if len(x) != len(y):
            return "%s: %d items != %d" % (path, len(x), len(y))
        for i, (p, q) in enumerate(zip(x, y)):
            d = consumer_diff(p, q, "%s[%d]" % (path, i))
            if d:
                return d
        return None
    return None if x == y else "%s: %r != %r" % (path, x, y)


def consumers(lv, work, where):
    """N1.2 (ii), after #658 W910 (W906): the SHIPPED program on OUR omcid's API (omci_mib --json)
    vs THE ORACLE ROUTE (ORACLE_RUN_UC: the same MIB as omcid's text, through the tests' parser and the API model, into the same
    modules) at this checkpoint: the documents equal but the declared fields"""
    cb = ConsumerBox(lv, work)
    out = {"at": where, "diffs": []}
    # both builds read a MIB the provider finished: the consumers do not read one reset less than 15 s ago (W760's window — the
    # API's mib.state quiet_ms; the pipe's gate is off in the box), so wait for it (the harness feeds frames back to back)
    t0 = time.monotonic()
    while time.monotonic() - t0 < 30:
        st = lv.call("mib.state")
        q = (st or {}).get("quiet_ms")
        if isinstance(q, int) and q >= 15500:
            break
        time.sleep(0.5)
    out["waited_s"] = round(time.monotonic() - t0, 1)
    # the API route: the shipped program (it loads mem_admit.uc first, as on the unit)
    rc2, o2, e2 = cb.run(["/usr/bin/omci_mib", "--json", "--no-cache", "--root", "/sbx", "--ubus-socket", "/xrun/ubus.sock"])
    # the oracle route: what text cannot carry is the API's (mib.state), read now, right after the API route
    st = lv.call("mib.state")
    if not isinstance(st, dict) or st.get("ok") is not True:
        out["diffs"].append("BROKEN PROBE: the API's mib.state did not answer (%r)" % (str(st)[:200],))
        return out
    # (r684 part MB2: and whose each class's layout is — mib.dump's class `layout` / `added`, which no text prints)
    _p, _m, meta = dump_all(lv, values=False)
    if _m is None:
        out["diffs"].append("BROKEN PROBE: the API's mib.dump did not answer (%r)" % (str(meta)[:200],))
        return out
    stated = {c: {"layout": v.get("layout"), "added": v.get("added")} for c, v in meta.items()}
    open(os.path.join(cb.root, "tmp/real.json"), "w").write(json.dumps({"state": st, "stated": stated}))
    rc1, o1, e1 = cb.run(["/usr/bin/ucode", "/tmp/oracle_run.uc"])
    try:
        x, d2 = json.loads(o1), json.loads(o2)
    except ValueError:
        out["diffs"].append("mib: no document (oracle rc %s / API rc %s): %r %r / %r %r" % (rc1, rc2, o1[:200], e1[-300:], o2[:200],
                                                                                      e2[-300:]))
        return out
    if x.get("error"):
        out["diffs"].append("BROKEN PROBE: %s %s" % (x["error"], e1[-300:]))
        return out
    d1 = x.get("mib") or {}
    s1, s2 = d1.get("mib", {}), d2.get("mib", {})
    out["mib"] = {"mes": len(s1.get("mes", [])), "oracle_mes": x.get("mes"), "api_calls": s2.get("api_calls"),
                  "api_pages": s2.get("api_pages"), "build_ms": [s1.get("build_ms"), s2.get("build_ms")]}
    if rc1 != 0 or rc2 != 0 or not s1.get("complete") or not s2.get("complete") or not s1.get("mes"):
        out["diffs"].append("mib: rc %s / %s, complete %s / %s: oracle %s / API %s %s" % (
            rc1, rc2, s1.get("complete"), s2.get("complete"), (s1.get("errors") or [])[:2], (s2.get("errors") or [])[:2], e2[-200:]))
    d = consumer_diff(consumer_norm(d1, MIB_DECLARED), consumer_norm(d2, MIB_DECLARED))
    if d:
        out["diffs"].append("mib.json oracle vs API: %s" % d[:500])
    out["ident"], d = ident_pair(lv)
    out["diffs"] += d
    return out


IDENT_ATTRS = ((256, (1, 2)), (257, (1,)), (7, (1,)))


def ident_pair(lv):
    """N1.4 (DESIGN_N1 §4 N1.4): rpcd's identity read-back — `me.get` raw (the API, as luci.gpon ident_me_get asks it: the
    class's attributes in one call, unmasked) == `meadg C 0 A` hex for ONU-G 256/1 + 256/2, ONU2-G 257/1, ME 7 7/1 ->
    ({"C/A": hex}, [diff])"""
    ident, diffs = {}, []
    for cls, attrs in IDENT_ATTRS:
        rep = lv.call("me.get", {"class": cls, "inst": 0, "attrs": list(attrs)})
        for n in attrs:
            o = lv.pipe("meadg %d 0 %d\n" % (cls, n))
            m = re.search(r"errorcode=0 attr_data=([0-9a-fA-F \t]*)", o)
            pipe = "".join("%02x" % int(g, 16) for g in m.group(1).split()) if m else None
            a = ((rep or {}).get("attrs") or {}).get(str(n)) if (rep or {}).get("ok") is True else None
            api = a.get("raw") if isinstance(a, dict) else None
            ident["%d/%d" % (cls, n)] = pipe
            if pipe is None or api != pipe:
                diffs.append("identity %d/0 attr %d: meadg %r (%r) vs me.get %r" % (cls, n, pipe, o[:120], api))
    return ident, diffs


# N1.4 over #621 Step 3's identity matrix (DESIGN_N1 §4 N1.4): src/omcid/identequiv/ident_matrix.py's identity configurations
# that reach the four attributes — each a whole session of OUR omcid in its UCI start (no argv: it configures itself from
# etc/config/gpon, the identity options set before it starts), then ident_pair at the end. The matrix must MOVE every attribute
# (METHOD 15: an equality over one value proves one value)
IDENT_CASES = ("none", "image_default", "vendor_HWTC", "vendor__0ABC", "equip_HG8240H5", "equip_ABCDEFGHIJKLMNOPQRSTU",
               "ver_V5R019C10S125", "ver_ABCDEFGHIJKLMNOP", "pad_both_space", "pad_first0_nul", "all_all3", "sw12", "sw_esc",
               "sw_first0", "full")
IDENT_UCI = {}


def ident_matrix_run(x, sess, work, build):
    sys.path.insert(0, os.path.join(TOP, "src", "omcid", "identequiv"))
    import ident_matrix as im
    cases = {c[0]: c for c in im.cases()}
    missing = [n for n in IDENT_CASES if n not in cases]
    if missing:
        broken("identmatrix: ident_matrix.py has no case(s) %s (renamed? re-aim IDENT_CASES)" % missing)
    rows, diffs = [], []
    for n in IDENT_CASES:
        a = mk_args(x, sess)
        a.ours_argv = "none"
        frames = frames_of(a, sess, work, x.stock2)
        got = {}

        def at_end(lv):
            ident, d = ident_pair(lv)
            # W1189: a UCI start has a configuration to export — the method's document, not its refusal (profile_export_doc);
            # W1230: and a configuration a draft is laid over (profile_resolve_doc's UCI half: the equiv check's starts are argv)
            got["r"] = (ident, d + profile_export_doc(lv, "end", refused=False) + profile_resolve_doc(lv, "end"))
        # (the harness's gpon config is stock2's, with `mib_customized '0'`: no identity input since #658 D2, W906)
        IDENT_UCI.update(on=True, mib=a.mib, opts=dict(cases[n][1]))
        try:
            run_session(x, a, build, work, frames, "id_" + n, at_end=at_end)
        finally:
            IDENT_UCI.clear()
        ident, d = got.get("r", ({}, ["no end state reached"]))
        rows.append({"case": n, "uci": cases[n][1], "ident": ident})
        diffs += ["%s: %s" % (n, v) for v in d]
        print("  identmatrix %-28s %s" % (n, "ok" if not d else "%d diff(s)" % len(d)), flush=True)
    distinct = {"%d/%d" % (c, k): len(set(r["ident"].get("%d/%d" % (c, k)) for r in rows)) for c, ks in IDENT_ATTRS for k in ks}
    still = [k for k, v in distinct.items() if v < 2]
    if still:
        diffs.append("the matrix never moved %s (one value each: nothing was compared across configurations)" % still)
    return {"session": sess, "identmatrix": {"cases": rows, "distinct": distinct, "diffs": diffs}}


# ====================================================================================================== A4
def ring_head(root):
    rg = omci_log.read_recording(recording_path(root))
    return rg[0]["head"] if rg else 0


def ring_check(lv, sub_from, evs):
    """one omcid.omci event per ring record since the subscription — the ring's head counts every record ever written
    (the ring keeps the last 1023): as many events as records, numbered the same; and for each record still in the ring:
    direction, flags, length, the bytes (a record marked SECRET: the bytes outside what the event blanked)"""
    diffs = []
    head = ring_head(lv.root)
    om = [(t, d) for t, d, _tm in evs if t in ("rx", "tx")]
    if len(om) != head - sub_from:
        diffs.append("%d omcid.omci events for %d ring records written since the subscription" % (len(om), head - sub_from))
    by_n = {}
    for t, e in om:
        if e.get("n") in by_n:
            diffs.append("two events numbered %s" % e.get("n"))
        by_n[e.get("n")] = (t, e)
    fl = {0x10: "held", 0x20: "internal"}   # (0x08 "changed" went with the rules engine, W1099)
    recs = [r for r in read_ring(lv.root) if r[0] >= sub_from]
    for n, dr, flags, ln, msg in recs:
        if n not in by_n:
            diffs.append("record %d: no event" % n)
            continue
        t, e = by_n[n]
        want = sorted(v for b_, v in fl.items() if flags & b_)
        hx = bytes.fromhex(e.get("hex", ""))
        if t != ("rx" if dr == 0 else "tx"):
            diffs.append("record %d: direction %d, event %s" % (n, dr, t))
        if sorted(e.get("flags", [])) != want:
            diffs.append("record %d: flags %s vs %s" % (n, e.get("flags"), want))
        if e.get("len") != ln:
            diffs.append("record %d: len %s vs %s" % (n, e.get("len"), ln))
        k = min(len(msg), ln)                   # (omcid's log: the whole message; a version-2 ring: 48 bytes)
        if flags & 0x02:            # D38 (W815): the writer marks nothing
            diffs.append("record %d: SECRET flagged in the ring (the writer must mark nothing)" % n)
        if "secret" in e:
            diffs.append("record %d: a secret member in the event (D38: the bytes as recorded, no mark)" % n)
        if hx[:k] != msg[:k]:
            diffs.append("record %d: bytes differ (D38: the event carries the message as recorded)" % n)
    return len(recs), diffs


# TASKS #632 N2.7: the engine's detectors' refusal rule (src/omcid/pol/pol_det.c pol_det_tx), restated here from the message
# format, not imported: a response (AK, not AR) of an action whose answer carries a result (omio.h OMIO_RESULT_ACTIONS), its result
# nibble (baseline byte 8, extended byte 10) neither 0 (success) nor 6 (busy) — and only an answer omcid TRANSMITTED: the detector
# is fed from omci_tx after the driver took the message (omcid_detect.h), so a record flagged DROPPED (omci_log.h OLOG_F_DROPPED:
# not sent — a notification rule dropped it, or, with INTERNAL, an rmr injection's answer omcid held) is no refusal. W897
# (2026-10-24): without this a held refusal (then the policy check's own ubus `simulate` of a Get of ME 65471, result 4) counted,
# and `events` failed by one whenever it ran after `policy`
DET_RESULT_ACTIONS = {4, 6, 8, 9, 15, 18, 19, 20, 21, 22, 23, 24, 25, 26, 28, 29}
DET_SIG_N = 32                     # pol_det.h POL_DET_SIG_N: the signatures one MIB-reset cycle remembers
REC_DROPPED = 0x10                 # omci_log.h OLOG_F_DROPPED
# the events check's own held refusal (W897): a baseline Get (AR, action 9) of ME 0xffdc = 65500, instance 0, mask 0x8000, by
# rmr with an injection TCI (omio.h omio_injection_tci: 0xFE00-0xFEFF omci-utils-ng's) — its answer is HELD, recorded
# DROPPED | INTERNAL and never transmitted (OMCID-FIX(rmr injection answers held)); W906: the ubus simulate it used went
HELD_REFUSAL_GET = bytes([0xfe, 0x01, 0x49, 0x0a, 0xff, 0xdc, 0x00, 0x00, 0x80, 0x00] + [0] * 30)


def det_refusals(recs):
    """[(n, class, instance, action, result)] of the transmitted records the refusal rule names"""
    out = []
    for n, dr, flags, ln, msg in recs:
        if dr == 0 or flags & REC_DROPPED or len(msg) < 8 or msg[3] not in (0x0A, 0x0B):
            continue
        mt = msg[2]
        act = mt & 0x1f
        if not mt & 0x20 or mt & 0x40 or act not in DET_RESULT_ACTIONS:
            continue
        rpos = 10 if msg[3] == 0x0B else 8
        if len(msg) <= rpos or (msg[rpos] & 15) in (0, 6):
            continue
        out.append((n, int.from_bytes(msg[4:6], "big"), int.from_bytes(msg[6:8], "big"), act, msg[rpos] & 15))
    return out


def det_check(lv, sub_from, evs, head0_complete):
    """TASKS #632 N2.7: omcid's detector events against the SAME run's recording — one omci.refused per transmitted refusal (the
    rule restated above), in order, with its class / instance / action / result; `fresh` true the first time a (class, action,
    result) shows in the MIB-reset cycle; omci.provisioned / omci.stall at most one per cycle; status's detect counters == the
    events seen (subscribed before the first frame); omci_stats.json written — its counters present (omcid's memory since TASKS
    #632 W832), this omcid alone attached, the downstream stamp later than the start (the loop clock moves)"""
    diffs = []
    recs = [r for r in read_ring(lv.root) if r[0] >= sub_from]
    want = det_refusals(recs)
    got = [d_ for t, d_, _tm in evs if t == "omci.refused"]
    full = head0_complete and len(recs) == ring_head(lv.root) - sub_from
    if full:
        if len(got) != len(want):
            diffs.append("%d omci.refused events for %d refusals the recording holds" % (len(got), len(want)))
        for (n, c, i, a, r_), e in zip(want, got):
            if (e.get("class"), e.get("instance"), e.get("action"), e.get("result")) != (c, i, a, r_):
                diffs.append("record %d: refusal %d/%d action %d result %d, event %s" % (n, c, i, a, r_, json.dumps(e)))
                break
        # fresh: a (class, action, result) not seen since the last downstream MIB reset (the cycle's signature set)
        seen, k = set(), 0
        for n, dr, flags, ln, msg in recs:
            if dr == 0 and len(msg) >= 8 and msg[3] in (0x0A, 0x0B) and (msg[2] & 0x1f) == 15 and msg[2] & 0x40 and \
                    int.from_bytes(msg[4:6], "big") == 2:
                seen = set()
            if k < len(want) and want[k][0] == n:
                sig = want[k][1:2] + want[k][3:5]
                fresh = len(seen) >= DET_SIG_N or sig not in seen      # a full set: every refusal counts as fresh
                if k < len(got) and bool(got[k].get("fresh")) != fresh:
                    diffs.append("record %d: fresh %s, the cycle's signatures say %s" % (n, got[k].get("fresh"), fresh))
                    break
                if len(seen) < DET_SIG_N:
                    seen.add(sig)
                k += 1
    prov = [d_ for t, d_, _tm in evs if t == "omci.provisioned"]
    cyc = [d_.get("cycle") for d_ in prov]
    if len(set(cyc)) != len(cyc):
        diffs.append("two omci.provisioned events for one cycle: %s" % cyc)
    st = lv.call("status") or {}
    det = st.get("detect")
    if not isinstance(det, dict):
        diffs.append("status has no detect")
    else:
        if det.get("refused") != len(got) or det.get("provisioned") != len(prov):
            diffs.append("status detect refused %s / provisioned %s, events %d / %d" % (det.get("refused"), det.get("provisioned"),
                                                                                     len(got), len(prov)))
        stalls = [d_ for t, d_, _tm in evs if t == "omci.stall"]
        if det.get("stalls", 0) + det.get("o5_silences", 0) != len(stalls):
            diffs.append("status detect stalls %s + o5 %s, %d omci.stall events" % (det.get("stalls"), det.get("o5_silences"),
                                                                                   len(stalls)))
    doc = None
    end = time.time() + 8                      # omcid writes omci_stats.json at most every 5 s, on a change
    while time.time() < end and doc is None:
        try:
            doc = json.load(open(lv.root.p("var/run/omci-ng/omci_stats.json")))
        except (OSError, ValueError):
            time.sleep(0.5)
    if doc is None:
        diffs.append("omci_stats.json not written")
    else:
        # TASKS #632 W832: the counters are omcid's memory — always there; the stamps move with omcid's loop clock (the
        # last downstream message came well after omcid's start)
        sec = doc.get("omci_stats") or {}
        dn = sec.get("down") or {}
        if sec.get("page", {}).get("attaches") != 1:
            diffs.append("omci_stats.json: page %s (want attaches 1)" % sec.get("page"))
        if not dn.get("messages") or not dn.get("last_s", 0) > sec.get("page", {}).get("created_s", 0):
            diffs.append("omci_stats.json: down %s messages, last_s %s not after created_s %s (the loop clock does not move?)" % (
                dn.get("messages"), dn.get("last_s"), sec.get("page", {}).get("created_s")))
    return {"refusals": len(want), "refused_events": len(got), "compared": full, "provisioned_events": len(prov),
            "fresh": sum(1 for e in got if e.get("fresh"))}, diffs


# ====================================================================================================== A3
def race(lv, iters=100):
    """W758's sequence with the gate OFF (the harness's pipe client has no gate): an OLT MIB reset (then a Set of the
    data sync's ME so the next one rebuilds) released WHILE a paged mib.dump is in flight; every 4th iteration a one-call
    dump, me.get, pipe md and meadg instead. Verdict per iteration: the daemon alive and answering, every page of a
    completed paged dump of ONE (gen, seq), a paged dump across a rebuild answering "changed" (never a mixed set), a
    one-call dump carrying one gen."""
    res = {"iterations": 0, "paged_completed": 0, "paged_changed": 0, "torn": 0, "one_call": 0, "one_call_bad": 0,
           "pipe_md_ok": 0, "pipe_md_bad": 0, "meadg_ok": 0, "me_get_ok": 0, "stalls": 0, "gens": set(), "max_reply_s": 0.0,
           "pipe_inflight": 0, "pipe_inflight_bad": 0}
    tci = 0x3000
    c2 = uw.Client(lv.sock(), timeout=120)
    for it in range(iters):
        res["iterations"] += 1
        # make the next MIB reset REBUILD: a non-zero data sync (an OLT Set of a writable attribute moves it)
        tci += 1
        lv.inject(ox.baseline(tci, 8, 2, 0, b"\x80\x00" + bytes([it % 200 + 1])))
        out = {}
        mode = it % 4
        if mode == 3:
            th_res = {}
            before = [(r[0], r[1]) for r in parse_md(lv.pipe("md\n"))[0]]

            def one_call():
                st, r = c2.call("omcid", "mib.dump", {})
                th_res["r"] = r

            # TASKS #632 step 3 (W830): W758's crash shape with the MIB-quiet gate gone — a command-line request in flight while
            # the MIB reset is released: `md` on every other such iteration, `meadg 2 0 1` (pon_watch's fallback key) on the rest.
            # (Until W914 the request went through the FIFO pipe, ONE client at a time — its one shared ack FIFO let two readers
            # take each other's replies, measured 2026-10-20; since W914 it is a `cli` call, the FIFO gone)
            inflight = "md\n" if (it // 4) % 2 == 0 else "meadg 2 0 1\n"

            def pipe_req():
                th_res["pipe"] = lv.pipe(inflight)
            ths = [threading.Thread(target=one_call), threading.Thread(target=pipe_req)]
            for t_ in ths:
                t_.start()
            tci += 1
            rep, dt = lv.inject(ox.baseline(tci, 15, 2, 0))
            for t_ in ths:
                t_.join(120)
            res["pipe_inflight"] += 1
            pr_ = th_res.get("pipe") or ""
            if inflight.startswith("md"):
                rows_, found_ = parse_md(pr_)
                ok_ = found_ is not None and found_ == len(rows_)
            else:
                ok_ = re.match(r"^errorcode=0 attr_data=", pr_) is not None
            if not ok_:
                res["pipe_inflight_bad"] += 1
                res.setdefault("pipe_inflight_bad_first", "%s -> %r" % (inflight.strip(), pr_[:160]))
            if not rep:
                res["stalls"] += 1
            r = th_res.get("r")
            after = [(r_[0], r_[1]) for r_ in parse_md(lv.pipe("md\n"))[0]]
            res["one_call"] += 1
            got = [(m["class"], m["inst"]) for m in (r or {}).get("mes", [])]
            if not r or not r.get("ok") or r.get("me_count") != len(got) or got not in (before, after):
                res["one_call_bad"] += 1
            md = lv.pipe("md\n")
            rows, found = parse_md(md)
            if found is not None and found == len(rows):
                res["pipe_md_ok"] += 1
            else:
                res["pipe_md_bad"] += 1
            if re.match(r"^errorcode=0 attr_data=", lv.pipe("meadg 2 0 1\n")):
                res["meadg_ok"] += 1
            g = lv.call("me.get", {"class": 2, "inst": 0})
            if g and g.get("ok"):
                res["me_get_ok"] += 1
        else:
            pages, cur, first = [], None, None
            box = {}

            def paged():
                nonlocal cur
                try:
                    while True:
                        args = {"max_bytes": 4096}
                        if cur:
                            args["cursor"] = cur
                        st, r = c2.call("omcid", "mib.dump", args)
                        if not r:
                            box["err"] = st
                            return
                        if r.get("ok") is not True:
                            box["changed"] = r.get("error") == "changed"
                            return
                        pages.append(r)
                        cur = r.get("next")
                        if not cur:
                            return
                        if len(pages) == 2:
                            box["ev"].set()        # in flight: two pages taken, more to come
                except OSError as e:
                    box["err"] = str(e)
            box["ev"] = threading.Event()
            th = threading.Thread(target=paged)
            th.start()
            box["ev"].wait(60)
            tci += 1
            rep, dt = lv.inject(ox.baseline(tci, 15, 2, 0))
            th.join(300)
            res["max_reply_s"] = max(res["max_reply_s"], dt if rep else 0)
            if not rep:
                res["stalls"] += 1
            if box.get("changed"):
                res["paged_changed"] += 1
            elif pages and not pages[-1].get("next"):
                res["paged_completed"] += 1
                if len({(p["gen"], p["seq"]) for p in pages}) != 1:
                    res["torn"] += 1
            else:
                res["stalls"] += 1
            for p in pages:
                res["gens"].add(p["gen"])
        st = lv.call("mib.state")
        if not st or not st.get("ok"):
            res["stalls"] += 1
    c2.close()
    res["gens"] = len(res["gens"])
    res["alive"] = lv.pr.poll() is None
    return res



# ====================================================================================================== TASKS #632 step 3: stuck
def stuck(lv, work):
    """the monitor's omcid-stuck check on THIS daemon (the docstring's `stuck`); -> the phases' verdicts"""
    probe = os.path.join(TOP, "build", "mips", "mon_stuck_probe")
    if not os.path.isfile(probe):
        broken("stuck: no %s (make build/mips/mon_stuck_probe)" % probe)
    doc = lv.root.p("var/run/omci-ng/omcid.json")
    drv = os.path.join(work, "onu_status.%s" % lv.tag)
    try:
        pid = int(json.load(open(doc))["pid"])
    except (OSError, ValueError, KeyError) as e:
        broken("stuck: omcid.json unreadable: %s" % e)
    def drv_put():
        tmp = drv + ".tmp"
        open(tmp, "w").write("spinlocks\nPLOAM[0]\nOMCI downstream = %d\nOMCI dropped downstream = 0\n" % lv.k)
        os.replace(tmp, drv)
    drv_put()
    pr = subprocess.Popen(["qemu-mips-static", "-cpu", ox.QCPU, probe, doc, drv, "600"],
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    lines, marks = [], {}
    def reader():
        for l in pr.stdout:
            lines.append((time.monotonic(), l.strip()))
    th = threading.Thread(target=reader, daemon=True)
    th.start()
    tci = [0x3a00]

    def get_wait():
        tci[0] = tci[0] + 1 & 0xffff
        lv.inject(ox.baseline(tci[0], 9, 256, 0, b"\x80\x00"), timeout=20)
        drv_put()

    def frame_nowait():
        tci[0] = tci[0] + 1 & 0xffff
        lv.inject(ox.baseline(tci[0], 9, 256, 0, b"\x80\x00"), wait_reply=False)
        drv_put()

    def verdicts(t0, t1):
        return [(t, l) for t, l in lines if t0 <= t <= t1 and ("verdict=A" in l or "verdict=B" in l)]
    out = {}
    try:
        time.sleep(3)
        # ALIVE: an OLT polling every 0.5 s, every Get answered
        t0 = time.monotonic()
        while time.monotonic() - t0 < 40:
            get_wait()
            time.sleep(0.5)
        out["alive"] = {"s": 40, "verdicts": verdicts(t0, time.monotonic())}
        # SLOW: a long MIB upload while the daemon runs 0.4 s of every second (SIGSTOP 0.6 s / SIGCONT) — slow, alive
        stop = threading.Event()
        def duty():
            while not stop.is_set():
                os.kill(pid, signal.SIGSTOP)
                time.sleep(0.6)
                os.kill(pid, signal.SIGCONT)
                time.sleep(0.4)
        dt = threading.Thread(target=duty, daemon=True)
        t0 = time.monotonic()
        tci[0] = tci[0] + 1 & 0xffff
        rep, _ = lv.inject(ox.baseline(tci[0], 13, 2, 0), timeout=60)
        drv_put()
        n_up = int.from_bytes(rep[8:10], "big") if rep and len(rep) >= 10 else 0
        dt.start()
        k, answered = 0, 0
        while time.monotonic() - t0 < 60:
            tci[0] = tci[0] + 1 & 0xffff
            r_, _ = lv.inject(ox.baseline(tci[0], 14, 2, 0, (k % max(n_up, 1)).to_bytes(2, "big")), timeout=30)
            drv_put()
            answered += 1 if r_ else 0
            k += 1
        stop.set()
        dt.join(5)
        os.kill(pid, signal.SIGCONT)
        out["slow"] = {"s": 60, "upload_nexts": k, "answered": answered, "upload_size": n_up,
                       "verdicts": verdicts(t0, time.monotonic())}
        time.sleep(3)
        for _ in range(4):
            get_wait()
        # HANG: stopped; the OLT's frames still reach the driver, 2 a second
        def hang(name):
            os.kill(pid, signal.SIGSTOP)
            t0 = time.monotonic()
            v = []
            while time.monotonic() - t0 < 75 and not v:
                frame_nowait()
                time.sleep(0.5)
                v = verdicts(t0, time.monotonic())
            os.kill(pid, signal.SIGCONT)
            out[name] = {"verdict_after_s": round(v[0][0] - t0, 1) if v else None, "line": v[0][1] if v else None}
        hang("hang")
        # RECOVER: running again; it drains what queued and answers — no new verdict
        t0 = time.monotonic()
        while time.monotonic() - t0 < 30:
            get_wait()
            time.sleep(0.5)
        out["recover"] = {"s": 30, "verdicts": verdicts(t0 + 2, time.monotonic())}
        hang("hang2")
    finally:
        try:
            os.kill(pid, signal.SIGCONT)
        except OSError:
            pass
        pr.kill()
        pr.wait(10)
        th.join(5)
    out["alive_after"] = lv.pr.poll() is None
    open(os.path.join(work, "stuck_probe.%s.log" % lv.tag), "w").write("\n".join("%.1f %s" % (t, l) for t, l in lines) + "\n")
    return out

# ====================================================================================================== R4
def latency(lv, n=10):
    """a Get of ONU data released idle vs released while a full mib.dump runs (wall s under qemu: the frame waits the
    dump out, DESIGN_N1 §2.1 / R4) + the daemon's own status api.max_ms"""
    tci = 0x3800
    idle, busy = [], []
    c2 = uw.Client(lv.sock(), timeout=120)
    for i in range(n):
        tci += 1
        rep, dt = lv.inject(ox.baseline(tci, 9, 2, 0, b"\x80\x00"))
        idle.append(dt)
        box = {}
        t0 = time.monotonic()

        def dump():
            st, r, size = c2.call_raw_size("omcid", "mib.dump", {"max_bytes": 786432})
            box["size"] = size
            box["t"] = time.monotonic() - t0
        th = threading.Thread(target=dump)
        th.start()
        time.sleep(0.002)
        tci += 1
        rep, dt = lv.inject(ox.baseline(tci, 9, 2, 0, b"\x80\x00"))
        th.join(120)
        busy.append(dt)
        box_size = box.get("size")
    st = lv.call("status")
    c2.close()
    api = (st or {}).get("api", {})
    return {"idle_s": [round(x, 4) for x in idle], "during_dump_s": [round(x, 4) for x in busy],
            "dump_bytes": box_size, "api": api}


# ====================================================================================================== R1
def ubusd_pid(root):
    want = os.path.realpath(root.R)
    for d in os.listdir("/proc"):
        if not d.isdigit():
            continue
        try:
            if os.path.realpath("/proc/%s/root" % d) != want:
                continue
            cmd = open("/proc/%s/cmdline" % d, "rb").read().split(b"\0")
        except OSError:
            continue
        if any(c.endswith(b"ubusd") for c in cmd[:3]):
            return int(d)
    return None


def r1(lv):
    """(a) a subscriber that never reads, (b) ubusd STOPPED: Sets flow (each a mib.change); the OLT's frames are answered
    throughout; status events.omcid.dropped counts the drops (read once ubusd runs again); a `cli` md started during the stop
    is answered whole once ubusd runs again (W914)"""
    out = {}
    lazy = uw.Client(lv.sock(), timeout=60)
    lazy.subscribe("omcid")
    lazy.subscribe("omcid.omci")           # never read: ubusd queues for it, then drops (its 1 MiB tx queue)
    tci = 0x3c00
    t0 = time.monotonic()
    ans = 0
    for i in range(300):
        tci += 1
        rep, dt = lv.inject(ox.baseline(tci, 8, 2, 0, b"\x80\x00" + bytes([i % 200 + 1])))
        ans += rep is not None
    out["lazy_subscriber"] = {"sets": 300, "answered": ans, "s": round(time.monotonic() - t0, 2)}
    pid = ubusd_pid(lv.root)
    if not pid:
        out["ubusd_stopped"] = "no ubusd pid found: not run"
        lazy.close()
        return out
    st0 = lv.call("status")
    # W914 (TASKS #658 D3): the command line is omcid's ubus method `cli` — it rides ubusd like every method, so it cannot
    # answer while ubusd is stopped (the FIFO pipe that could is gone; until W914 this step read `md` through it DURING the
    # stop). Now a `md` is STARTED during the stop (its request waits in ubusd's socket) and must be answered whole once ubusd
    # runs again: the command line recovers with ubusd, and omcid's loop never blocked on the stalled bus
    md_rep, md_t = [], {}

    def md_call():
        md_rep.append(lv.pipe("md\n"))
        md_t["done"] = time.monotonic()
    th = threading.Thread(target=md_call, daemon=True)
    os.kill(pid, signal.SIGSTOP)
    try:
        ans, lat, miss, sent = 0, [], 0, 0
        th.start()
        for i in range(400):
            tci += 1
            rep, dt = lv.inject(ox.baseline(tci, 8, 2, 0, b"\x80\x00" + bytes([i % 200 + 1])), timeout=20)
            sent += 1
            ans += rep is not None
            lat.append(dt)
            miss = 0 if rep is not None else miss + 1
            if miss >= 3:
                break                       # omcid stopped answering (its loop is blocked): no need to wait out the rest
        md_during = bool(md_rep)            # answered while ubusd was stopped: impossible over ubus (a probe defect if so)
    finally:
        os.kill(pid, signal.SIGCONT)
        t_cont = time.monotonic()
    th.join(timeout=120)
    md_ok = bool(md_rep) and "Found" in md_rep[0] and not md_during
    time.sleep(1.0)
    st1 = lv.call("status")
    lazy.close()
    ev0, ev1 = (st0 or {}).get("events", {}), (st1 or {}).get("events", {})
    out["ubusd_stopped"] = {"sets": sent, "answered": ans, "max_reply_s": round(max(lat), 4), "cli_md_after_cont_ok": md_ok,
                            "cli_md_after_cont_s": round(md_t["done"] - t_cont, 3) if "done" in md_t else None,
                            "events_before": ev0, "events_after": ev1,
                            "dropped": {k: ev1.get(k, {}).get("dropped", 0) - ev0.get(k, {}).get("dropped", 0) for k in ev1}}
    return out


# ====================================================================================================== A6
def paging(lv):
    """A6 (DESIGN_N1 §4): the MIB filled to the node pool (OMCID_MIB_POOL 512): an ME 171 (rmr: the Create vlan_injector's
    replay sends) given 16 rx-table rows (meads attr 6), then ME 157 Large strings (376 bytes each, the widest class) until a
    create fails (mec) — then every page of a 4096-byte paging and of a cap-sized (786432) paging is within its budget (the
    blobmsg bytes the wire carries), and the two pagings' MEs concatenated are equal. (W906: the writes go through the command
    pipe, the one write path; me.set / me.create / simulate were removed with no caller.)"""
    created, rows = 0, 0
    content = bytes([0x02, 0x01, 0x01]) + bytes(29)            # association type 2 (PPTP UNI), pointer 0x0101
    lv.pipe("rmr %s\n" % " ".join("%02x" % b for b in ox.baseline(0x5001, 4, 171, 0x0909, content)))
    for k in range(16):
        row = bytes([0xf8, 0, 0, 0, 0x80, k + 1, 0, 0, 0x40, 0x0f, 0, 0, 0, 0x08, 0, k + 1])
        g = lv.pipe("meads 171 %d 6 %s\n" % (0x0909, " ".join("%02x" % b for b in row)))
        rows += g.startswith("errorcode=0")
    for inst in range(1, 700):
        r = lv.pipe("mec 157 %d 15\n" % inst)
        if not r.startswith("errorcode=0"):
            break
        created += 1
    st = lv.call("mib.state")
    out = {"created": created, "rows_set": rows, "me_count": st.get("me_count"), "pages_4096": 0, "pages_cap": 0,
           "max_page_4096": 0, "max_page_cap": 0, "diffs": []}
    c = lv.client()
    for budget in (4096, 786432):
        mes, cur, n, big = [], None, 0, 0
        while True:
            args = {"max_bytes": budget}
            if cur:
                args["cursor"] = cur
            stt, r, size = c.call_raw_size("omcid", "mib.dump", args)
            if not r or r.get("ok") is not True:
                out["diffs"].append("budget %d: %r" % (budget, r and r.get("error")))
                break
            n += 1
            big = max(big, size)
            if size > budget:
                out["diffs"].append("budget %d: a page of %d bytes" % (budget, size))
            mes += r["mes"]
            cur = r.get("next")
            if not cur:
                break
        out["pages_%s" % ("4096" if budget == 4096 else "cap")] = n
        out["max_page_%s" % ("4096" if budget == 4096 else "cap")] = big
        out.setdefault("mes", []).append(mes_norm(mes))
    if len(out["mes"]) == 2 and out["mes"][0] != out["mes"][1]:
        out["diffs"].append("the 4096-byte paging and the cap paging differ")
    if out["mes"] and len(out["mes"][0]) != st.get("me_count"):
        out["diffs"].append("%d MEs paged for me_count %s" % (len(out["mes"][0]), st.get("me_count")))
    out["mes"] = len(out["mes"][0]) if out.get("mes") else 0
    # R4's worst case: a frame released while the BIGGEST possible MIB (the pool full, the widest class) is dumped in one call
    out["latency_full_mib"] = latency(lv, 10)
    if created < 300 or rows < 16:
        out["diffs"].append("only %d ME 157 created / %d table rows set: the pool was not filled (BROKEN)" % (created, rows))
    return out


# ======================================================================== the bump-site scenario (R2's mutants)
SWIU_IMG = bytes((i * 7 + 3) % 251 for i in range(1500))


def scenario(lv):
    """one operation per bump site (omcid_ubusapi.h B1-B6), each the ONLY cover of what it does; a checkpoint (gen, seq,
    dump) after each. Self-check: every step must change the MIB's content (else the step proves nothing: BROKEN). The
    verdict is Property's: no (gen, seq) names two MIBs."""
    prop = Property()
    prop.VOL_EVERY = 1 << 30
    steps = []

    def point(label):
        _p, mes, _m = dump_all(lv)
        st = lv.call("mib.state")
        prop.points.append((len(prop.points), st["gen"], st["seq"], mes))
        steps.append((label, st["gen"], st["seq"]))
    _p, mes, _m = dump_all(lv)
    pptp = next((m["inst"] for m in mes if m["class"] == 11), None)
    point("start")
    lv.pipe("meads 2 0 1 05\n")                                                         # B5: an active ME's set
    point("B5 meads 2/0/1 = 5")
    lv.pipe("mr\n")                                                                        # B2: a rebuild
    point("B2 mr (rebuilds: data sync 5)")
    lv.pipe("meads 2 0 1 07\n")
    point("B5 meads 2/0/1 = 7 (the same seq as before the rebuild)")
    lv.pipe("mec * 45 7 0 1 1 32768 20 2 15 0 0 300\n")                                  # B3c: an INACTIVE ME
    point("B3c mec inactive 45/7")
    lv.pipe("meads 45 7 4 00 10\n")                                                     # B3s: its set (no update)
    point("B3s meads 45/7/4")
    lv.pipe("med 45 7\n")                                                               # B3d
    point("B3d med 45/7")
    # B1: a Create then a Delete FRAME (rmr = the frame path); the Delete runs no update
    sbc = bytes([0, 1, 1]) + struct.pack(">HHHH", 0x8000, 20, 2, 15) + bytes([0, 0]) + struct.pack(">I", 300)
    lv.pipe("rmr %s\n" % " ".join("%02x" % b for b in ox.baseline(0x7b01, 4, 45, 8, sbc)))
    point("B1 rmr Create 45/8")
    lv.pipe("rmr %s\n" % " ".join("%02x" % b for b in ox.baseline(0x7b02, 6, 45, 8)))
    point("B1 rmr Delete 45/8")
    if pptp is not None:                                                                 # B4: ARC switched off by an alarm
        lv.pipe("meads 11 %d 12 01\n" % pptp)
        lv.pipe("meads 11 %d 13 00\n" % pptp)
        point("meads 11 ARC 1 interval 0")
        lv.pipe("meas 11 %d 0 1\n" % pptp)
        point("B4 meas 11 %d alarm 0 (ARC off through the internal write)" % pptp)
    open(lv.root.p("tmp/swiu.img"), "wb").write(SWIU_IMG)                                 # B6: swiu on ME 7
    open(lv.root.p("proc/driver/onu/gpe_omci_dl_data"), "wb").write(SWIU_IMG)
    lv.pipe("swiu 1 0 0 /tmp/swiu.img\n")
    point("B6 swiu 1 0 0")
    v = prop.verdict()
    # the self-check: consecutive points must differ in content (each step stores something)
    hs = [hashlib.sha256(repr(stable(p[3], set())).encode()).hexdigest() for p in prop.points]
    vac = [steps[i][0] for i in range(1, len(hs)) if hs[i] == hs[i - 1]]
    return {"steps": steps, "violations": v["violations"], "vacuous_steps": vac}


# ================================================================================================== mutants
# (id, file, needle, replacement, the check that must FAIL) — each needle exactly once in its file
MUTANTS = [
    # TASKS #632 step 3 (W830): omcid.json `omci` — the monitor's liveness signal. A daemon that reads but does not count reads as
    # hung to the stuck check (verdict while ALIVE), and the facts check holds the counts to the feed
    ("omci_down_not_counted", "src/omcid/omcid_ubusapi.c", "\t\tg_omci.down++;\n", "\t\t(void)0;\n", "stuck"),
    ("omci_answers_not_counted", "src/omcid/omcid_ubusapi.c", "\t\tg_omci.answers++;\n", "\t\t(void)0;\n", "facts"),
    ("B1_frame", "src/omcid/omcid_ubusapi.c", "\tomcid_mib_touch(mib, !ok ? OMCID_CHG_NONE",
     "\tif (0) omcid_mib_touch(mib, !ok ? OMCID_CHG_NONE", "scenario"),
    ("B2_gen", "src/omcid/omcid_ubusapi.c", "\tm->gen++;\n\tm->seq = 0;", "\tm->seq = 0;", "scenario"),
    # (W906: re-anchored — the needle named `bit`, the code `mask` since meads wrote n attributes at once (TASKS #654), so
    #  build_mutant refused it as BROKEN PROBE)
    ("B3s_inactive_set", "src/omcid/omcid_cli.c", "\t\t\tomcid_mib_touch(mib, OMCID_CHG_NONE, cls, inst, mask);",
     "\t\t\t(void)mask;", "scenario"),
    ("B3c_create", "src/omcid/omcid_cli.c",
     "\t\tif (rc == CE_OK)\n\t\t\tomcid_mib_touch(mib, OMCID_CHG_CREATE, cls, inst, 0);   /* B3c",
     "\t\tif (0)\n\t\t\tomcid_mib_touch(mib, OMCID_CHG_CREATE, cls, inst, 0);   /* B3c", "scenario"),
    ("B3d_delete", "src/omcid/omcid_cli.c", "\t\tomcid_mib_touch(mib, OMCID_CHG_DELETE, cls, inst, 0);",
     "\t\t(void)0;", "scenario"),
    # B4 (an internal write, the ARC switched off by an alarm) has no bump of its own any more: omcid_attr_write bumps an ACTIVE
    # ME through omcid_me_update (B5's site, whose mutant the scenario catches) and only emits the
    # mib.change event itself, which no check here reads; its inactive arm is not driven by the scenario (2026-11-08)
    ("B5_update", "src/omcid/omcid_mib.c", "\tif (r == OMCI_MR_OK && mib)\n\t\tomcid_mib_touch(",
     "\tif (0)\n\t\tomcid_mib_touch(", "scenario"),
    ("B6_swiu", "src/omcid/omcid_cli.c", "\tomcid_mib_touch(c->mib, OMCID_CHG_OTHER, OMCID_SWIMAGE_CLASS, image, 0);",
     "\t(void)0;", "scenario"),
    ("cursor_guard", "src/omcid/omcid_ubusapi.c", "\t\tif (g != mib->gen || q != mib->seq) {", "\t\tif (0) {", "race"),
    ("render_raw", "src/omcid/omcid_ubusapi.c", "\t\trb->hex(rb->u, \"raw\", r->data + a->off, a->size);",
     "\t\trb->hex(rb->u, \"raw\", r->data + a->off, a->size ? a->size - 1u : 0u);", "equiv"),
    # W906 (after #658 W910): the shipped consumers read the API only — a value the API cuts must show in their documents
    # against the oracle route (omcid's text through the tests' parser)
    ("consumers_raw_cut", "src/omcid/omcid_ubusapi.c", "\t\trb->hex(rb->u, \"raw\", r->data + a->off, a->size);",
     "\t\trb->hex(rb->u, \"raw\", r->data + a->off, a->size ? a->size - 1u : 0u);", "consumers"),
    ("r1_headroom", "src/omcid/sysglue/ubus_glue.c", "\tif (!headroom_ok(obj, blob_raw_len(g_eb.b.head))) {",
     "\tif (0 && !headroom_ok(obj, blob_raw_len(g_eb.b.head))) {", "r1"),
    # D38 (W815): a credential re-masked / re-marked inside the API — equiv's d38 clear check must name it
    ("d38_remasked", "src/omcid/omcid_ubusapi.c", "\t\trb->hex(rb->u, \"raw\", r->data + a->off, a->size);",
     "\t\tif (omio_secret_attr(r->class_id, a->n)) rb->boolean(rb->u, \"masked\", true);\n"
     "\t\telse rb->hex(rb->u, \"raw\", r->data + a->off, a->size);", "equiv"),
    # (the omcid.omci event's renderer: the mutant blanks a byte where the event is built; a file #included by a source on the
    # line is mutable through build_mutant's includer rewrite)
    ("d38_events_blanked", "src/omcid/omcid_ubusapi.c", "\trb->hex(rb->u, \"hex\", m, len);",
     "\t{ static u8 z[2048]; u32 k = len < sizeof z ? len : (u32)sizeof z; memcpy(z, m, k); if (k > 12u) z[12] = 0;"
     " rb->hex(rb->u, \"hex\", z, k); }", "events"),
    # TASKS #632 N2.7 (W828): the engine's detectors — det_check must name each (the refusal events, the rule, the fresh flag)
    ("det_refused_not_sent", "src/omcid/omcid_sys_detect.c",
     "\tomcid_api_ev_refused(r.cls, r.inst, r.action, r.result, r.fresh);", "\t(void)r;", "events"),
    # W897: the other direction — a HELD answer (an rmr injection's: DROPPED | INTERNAL, never transmitted) fed to the detector
    # as if sent: an omci.refused for an answer the OLT never got. The events check's own held refusal (an rmr of a Get of ME
    # 65500 under an injection TCI) must name it
    ("det_held_published", "src/omcid/omcid_hook.c",
     "\t(void)omio_record(OMIO_DIR_UP, OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL, msg, len);",
     "\t(void)omio_record(OMIO_DIR_UP, OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL, msg, len);\n"
     "\t{ extern void omcid_det_tx(const u8 *m_, u32 l_); omcid_det_tx(msg, len); }", "events"),
    # (busy = result 6 is not a refusal: no recorded session holds a busy answer, so that rule's mutant is pol_det_mutants'
    # `tx_busy_is_refusal`, not one here — measured: it survived the anime4000 multivlan session, 2026-10-20)
    ("det_fresh_never_reset", "src/omcid/pol/pol_det.c", "\t\td->nsig = 0;", "\t\t(void)0;", "events"),
    # TASKS #632 W832: the OMCI counters' clock word frozen at omcid's start (omcid_main.c's per-pass omio_counters_clock gone):
    # det_check's "downstream stamp after the start" must name it
    # TASKS #632 W832: the counters continue across an omcid restart — the restore and the final write at the orderly end
    ("restore_skipped", "src/omcid/omcid_sys_stats.c", "\tomio_counters_restore(&prev);", "\t(void)prev;", "restart"),
    ("final_counts_not_flushed", "src/omcid/omcid_main.c",
     "\tomcid_stats_flush();       /* TASKS #632 W832: the exact final counts, which the next omcid of this boot continues from */",
     "\t(void)0;", "restart"),
    ("counters_clock_frozen", "src/omcid/omcid_main.c",
     "\t\t\tomio_counters_clock(now);                    /* TASKS #632 W832: the OMCI counters' stamps (once per pass) */",
     "\t\t\t(void)0;", "events"),
]


def build_mutant(x, mid, path, needle, repl, work):
    """the xdiff daemon's link line (make -n) with ONE source replaced by a mutated copy"""
    src = open(os.path.join(TOP, path)).read()
    if src.count(needle) != 1:
        broken("mutant %s: needle found %dx in %s" % (mid, src.count(needle), path))
    d = os.path.join(work, "mut_" + mid)
    os.makedirs(d, exist_ok=True)
    mpath = os.path.join(d, os.path.basename(path))
    open(mpath, "w").write(src.replace(needle, repl))
    r = subprocess.run(["make", "-n", "-B", "build/mips/omcid_xdiff"], cwd=TOP, capture_output=True, text=True)
    line = [l for l in r.stdout.replace("\\\n", " ").splitlines() if "-o build/mips/omcid_xdiff" in l]
    if not line:
        broken("mutant %s: no link line from make -n" % mid)
    cmd = line[-1].replace("-o build/mips/omcid_xdiff", "-o " + os.path.join(d, "omcid_xdiff"))
    # W1438: the link line names the daemon's OBJECTS (src/omcid/tool.mk OMCID_OBJS: build/mips/omcidobj/<source>.o, built by
    # the tree's make) and compiles omcidev_wrap.c; a source of the daemon is its object on the line, and the mutated copy
    # replaces that object (compiled by this command, with its flags). on_line: {source: the token that stands for it}
    on_line = {}
    for t in cmd.split():
        if t.startswith(XDIFF_OBJ_DIR) and t.endswith(".o"):
            on_line[t[len(XDIFF_OBJ_DIR):-2] + ".c"] = t
        elif t.endswith(".c"):
            on_line[t] = t
    if path in on_line:
        cmd = (cmd + " ").replace(" " + on_line[path] + " ", " " + mpath + " ", 1).rstrip()
    else:
        # W811 + W815 (2026-10-18, found by both): a file the daemon compiles by #include (omio_entry.c, inside
        # omcid_sys_hook.c as "../omci_io/omio_entry.c") is not on the link line — a plain replace silently built the
        # UNMUTATED daemon and the mutant "survived" (W815 refused such a file). The includer is copied beside the mutated
        # file with that one #include pointed at it, and the copy replaces the includer on the line; a file no source on the
        # line includes is still refused
        srcs = [t for t in on_line if os.path.isfile(os.path.join(TOP, t))]
        hit = None
        for t in srcs:
            txt = open(os.path.join(TOP, t), errors="replace").read()
            m = re.search(r'^#include "([^"]*\b%s)"' % re.escape(os.path.basename(path)), txt, re.M)
            if m and os.path.realpath(os.path.join(TOP, os.path.dirname(t), m.group(1))) == os.path.realpath(os.path.join(TOP, path)):
                hit = (t, txt, m.group(0))
                break
        if not hit:
            broken("mutant %s: %s is neither on the daemon's link line nor #included by a source on it" % (mid, path))
        t, txt, line_inc = hit
        ipath = os.path.join(d, "incl_" + os.path.basename(t))
        open(ipath, "w").write(txt.replace(line_inc, '#include "%s"' % mpath, 1))
        cmd = (cmd + " ").replace(" " + on_line[t] + " ", " " + ipath + " ", 1).rstrip()
        cmd = cmd.replace(" -o ", " -I%s -o " % os.path.join(TOP, os.path.dirname(t)), 1)
    # the mutated copy lives elsewhere: its quoted includes must still find the tree's headers
    cmd = cmd.replace(" -o ", " -I%s -I%s -o " % (os.path.join(TOP, os.path.dirname(path)), os.path.join(TOP, "src/omcid")), 1)
    env = dict(os.environ, STAGING_DIR=os.path.join(REPO, "openwrt-build/openwrt/staging_dir"))
    r = subprocess.run(cmd, shell=True, cwd=TOP, capture_output=True, text=True, env=env)
    if r.returncode:
        broken("mutant %s does not build: %s" % (mid, "\n".join(l for l in r.stderr.splitlines()
                                                                 if "STAGING_DIR" not in l)[-1500:]))
    return os.path.join(d, "omcid_xdiff")


# ================================================================================================ the runs
def check_session(x, sess, checks, work, build, abi):
    a = mk_args(x, sess)
    frames = frames_of(a, sess, work, x.stock2)
    if frames is None:
        return {"session": sess, "skipped": "inputs not found"}
    out = {"session": sess, "frames": len(frames), "mib": a.mib}
    prop = Property()
    facts = Facts()
    FACTS["want"] = "facts" in checks
    ev = {"head0": None, "sub": None}
    mid = max(0, len(frames) - 3)          # the provisioned state, before the then-reset frames

    def per_frame(lv, k):
        if "events" in checks and k == 0:
            ev["sub"] = uw.Client(lv.sock(), timeout=600)
            ev["sub"].subscribe("omcid")
            ev["sub"].subscribe("omcid.omci")
            ev["head0"] = ring_head(lv.root)
            ev["evs"] = []
        if ev["sub"]:
            ev["evs"] += ev["sub"].events()
        if "property" in checks:
            prop.at(lv, k)
        if "facts" in checks:
            facts.at(lv, k, frames)
        if "consumers" in checks and k == mid:
            out.setdefault("consumers", []).append(consumers(lv, work, "k%d (provisioned)" % k))
        if "equiv" in checks and k == mid:
            n, d = equiv_dump(lv, "k%d" % k)
            n2, d2 = equiv_attr(lv, "k%d" % k)
            out.setdefault("equiv", []).append({"at": "k%d (provisioned)" % k, "mes": n, "attrs": n2, "diffs": d + d2})

    def at_end(lv):
        lv.k = len(frames)
        if "consumers" in checks:
            out.setdefault("consumers", []).append(consumers(lv, work, "end (after the then-reset MIB reset)"))
        if "facts" in checks:
            facts.at(lv, "end", frames)
            facts.end(lv)
        if "equiv" in checks:
            n, d = equiv_dump(lv, "end")
            n2, d2 = equiv_attr(lv, "end")
            d3 = cli_cross(lv, "end")
            d4 = cli_method_equiv(lv, "end")              # W914: the method `cli` and its front end
            d5 = services_doc(lv, "end")                  # TASKS #672: the Service Map document
            d6 = tv_doc(lv, "end")                        # W1150: the TV document
            d7 = olt_asked_doc(lv, "end")                 # W1158: what the OLT asked
            d8 = profile_export_doc(lv, "end")            # W1189: the export of the profile in force
            d9 = profile_resolve_doc(lv, "end")           # W1230: the draft's preview
            d10 = unit_cells_doc(lv, "end")               # W1446 ED3: the card identity's read
            out.setdefault("equiv", []).append({"at": "end (after the then-reset MIB reset)", "mes": n, "attrs": n2,
                                                "diffs": d + d2 + d3 + d4 + d5 + d6 + d7 + d8 + d9 + d10})
        if "property" in checks:
            for _ in range(3):                    # back to back at idle: what moves with no frame
                _p, m1, _m = dump_all(lv)
                _p, m2, _m = dump_all(lv)
                if m1 and m2:
                    learn_volatile(m1, m2, prop.volatile)
        if ev["sub"]:
            # W897: the events check's OWN held refusal, so its result never depends on which other checks ran — an rmr (the
            # command pipe) of a Get of an ME class no template, shipped rule or check here creates (0xffdc = 65500) under an
            # injection TCI: omcid answers it refused, records it DROPPED | INTERNAL and never transmits it, so det_check must
            # count NO omci.refused for it (a daemon that published one fails "N+1 events for N refusals"; mutant
            # det_held_published). W906: the answer is read from the recording (the ubus simulate that returned it went)
            hp = lv.pipe("rmr %s\n" % " ".join("%02x" % b for b in HELD_REFUSAL_GET))
            held_d = []

            def held_recs():
                return [r for r in read_ring(lv.root) if r[0] >= ev["head0"] and r[1] == 1 and r[2] & REC_DROPPED
                        and r[4][:2] == HELD_REFUSAL_GET[:2] and r[4][4:6] == HELD_REFUSAL_GET[4:6]]
            hrec = ox.wait_for(held_recs, 10.0, step=0.05) or []
            evs = ev["evs"] + ev["sub"].events(wait=1.5)
            n, d = ring_check(lv, ev["head0"], evs)
            if not hp.startswith("errorcode=0"):
                held_d.append("BROKEN PROBE: the held-refusal control (rmr of a Get of ME 65500) answered %r" % hp[:80])
            elif not hrec:
                held_d.append("BROKEN PROBE: the held-refusal control's answer is not in the recording as DROPPED")
            elif len(hrec[-1][4]) <= 8 or (hrec[-1][4][8] & 15) in (0, 6):
                held_d.append("BROKEN PROBE: the held-refusal control's answer %s is no refusal" % hrec[-1][4][:12].hex())
            d += held_d
            det_res, det_d = det_check(lv, ev["head0"], evs, True)
            d += det_d
            types_ = {}
            for t, _d, _tm in evs:
                types_[t] = types_.get(t, 0) + 1
            gens = [p[1] for p in prop.points] if prop.points else []
            # TASKS #632 N2.7: a reset that KEPT the MIB (its data sync 0, a copy held) is a mib.reset {rebuilt: false} with the
            # generation unchanged — only the rebuilt ones move gen
            resets = [d_ for t, d_, _tm in evs if t == "mib.reset" and d_.get("rebuilt") is not False]
            kept = [d_ for t, d_, _tm in evs if t == "mib.reset" and d_.get("rebuilt") is False]
            olt = [d_ for t, d_, _tm in evs if t == "olt.identity"]
            fed131 = [f for f in frames if f.get("act") == 8 and f.get("cls") == 131]
            for k_ in kept:
                if k_.get("gen") not in [g for g in gens] and gens:
                    d.append("a kept MIB reset names gen %s, no checkpoint's (%s)" % (k_.get("gen"), sorted(set(gens))))
            ev_res = {"records": n, "types": types_, "diffs": d, "mib_reset_events": len(resets), "mib_reset_kept": len(kept),
                      "gen_moves_seen": (max(gens) - min(gens)) if gens else None,
                      "olt_identity_events": len(olt), "olt_g_sets_fed": len(fed131), "detect": det_res}
            seqs = [d_["ev"] for t, d_, _tm in evs if t not in ("rx", "tx")]
            if seqs and seqs != list(range(seqs[0], seqs[0] + len(seqs))):
                d.append("omcid's ev numbers have a gap (a dropped notification): %s..." % seqs[:5])
            if olt and fed131:
                last = fed131[-1]["frame"]
                vid = last[10:14].hex() if (last[8] << 8 | last[9]) & 0x8000 else None
                if vid and olt[-1].get("vendor_id") != vid:
                    d.append("olt.identity vendor_id %s vs the fed OLT-G Set's %s" % (olt[-1].get("vendor_id"), vid))
            if "property" in checks and gens and len(resets) != len({p[1] for p in prop.points}) - 1 and \
                    min(gens) == 1:
                d.append("mib.reset events %d vs the gens seen %s" % (len(resets), sorted({p[1] for p in prop.points})))
            # the reload / re-registration events (DESIGN_NATIVE_CONFIG §4.2): an explicit reregister through the API's object
            g0 = lv.call("mib.state")
            rr = lv.call("reregister", {"by": "api_xdiff", "reason": "events check"}, timeout=900)
            evs2 = ev["sub"].events(wait=2.0)
            g1 = lv.call("mib.state")
            ph = [d_.get("phase") for t, d_, _tm in evs2 if t == "session.reregister"]
            ca = [d_ for t, d_, _tm in evs2 if t == "config.applied"]
            mr = [d_ for t, d_, _tm in evs2 if t == "mib.reset"]
            ev_res["reregister"] = {"reply": (rr or {}).get("result"), "phases": ph, "config_applied": ca[-1:] or None,
                                    "mib_reset_by": [m_.get("by") for m_ in mr], "gen": [g0.get("gen"), g1.get("gen")],
                                    "last_reset_by": g1.get("last_reset", {}).get("by")}
            if ph != ["begin", "end"] or not ca or not ca[-1].get("reregistered") or \
                    [m_.get("by") for m_ in mr] != ["reregister"] or g1.get("gen") != g0.get("gen") + 1 or \
                    g1.get("last_reset", {}).get("by") != "reregister":
                d.append("reregister events: %s" % json.dumps(ev_res["reregister"]))
            out["events"] = ev_res
            ev["sub"].close()
        if "latency" in checks:
            out["latency"] = latency(lv)
        if "race" in checks:
            out["race"] = race(lv, x.race_iters)
        if "scenario" in checks:
            out["scenario"] = scenario(lv)
        if "paging" in checks:
            out["paging"] = paging(lv)
        if "r1" in checks:
            out["r1"] = r1(lv)
        if "stuck" in checks:
            out["stuck"] = stuck(lv, work)
    res, lv = run_session(x, a, build, work, frames, "ours", per_frame=per_frame, at_end=at_end)
    if "restart" in checks:
        out["restart"] = restart_check(x, a, build, work, frames)
    if "property" in checks:
        out["property"] = prop.verdict()
    if "facts" in checks:
        out["facts"] = facts.verdict()
    out["exit"] = res.get("exit")
    return out


STATS_DOC = "var/run/omci-ng/omci_stats.json"


def restart_check(x, a, build, work, frames):
    """TASKS #632 W832 (N2.7's "restart together"): omcid restarted in the same boot while the OLT's session goes on. A first
    daemon (`restart1`) runs the feed and, at its end, two OLT Gets 0.5 s apart and the pipe's `quit` — the second Get inside
    the document's 5-s rate limit, so only omcid's write at its orderly end holds it; its omci_stats.json is placed where the next omcid of
    the boot finds it, and a SECOND daemon (`restart2`) runs the same feed (without the Gets). Its document must CONTINUE the
    first's, as lib_hook's stats page did (it outlived every omcid in tmpfs): attaches 2, created_s the first's, every
    DOWNSTREAM counter = the first's + the feed's (twice the first's but the two Gets: the same frames, byte for byte), every
    upstream counter at least the first's; its syslog says so in one plain line"""
    first = os.path.join(work, "restart1", STATS_DOC)
    d = []
    gets = [ox.baseline(0x7e01, 9, 256, 0, b"\x80\x00"), ox.baseline(0x7e02, 9, 256, 0, b"\x40\x00")]

    answered = []

    def two_gets(lv):
        lv.k = max(lv.k, len(frames))       # (a session without per-frame checks never set it: the next frame's index)
        answered.append(lv.inject(gets[0])[0] is not None)
        time.sleep(0.5)
        answered.append(lv.inject(gets[1])[0] is not None)
        # the pipe's `quit` at once: omcid's orderly end (shutdown_daemon) comes inside the 5-s rate limit of the second Get,
        # so the document holds it only through the end's own write (omcid_stats_flush)
        cli_xdiff.transact(lv.root.R, b"quit\n", first_ms=2000, total_ms=3000)
    run_session(x, a, build, work, frames, "restart1", at_end=two_gets)
    if answered != [True, True]:
        return {"diffs": ["BROKEN: the two Gets at the first omcid's end were not both answered (%s)" % answered], "compared": 0}
    try:
        d1 = json.load(open(first))["omci_stats"]
    except (OSError, ValueError, KeyError):
        return {"diffs": ["BROKEN: the first omcid left no omci_stats.json at its end (%s)" % first], "compared": 0}
    # the second daemon: the feed alone (no Gets, no quit) — so a first document that lost its last Get (no write at the end) is
    # not mirrored by a second that lost the same one: the second must hold the first's counts + the feed's exactly
    run_session(x, a, build, work, frames, "restart2", carry={STATS_DOC: first})
    try:
        d2 = json.load(open(os.path.join(work, "restart2", STATS_DOC)))["omci_stats"]
    except (OSError, ValueError, KeyError):
        return {"diffs": ["the second omcid left no omci_stats.json"], "compared": 0}
    n = 0

    def cmp_(path, v1, v2, want):
        nonlocal n
        n += 1
        if v2 != want:
            d.append("%s: first %s, second %s, want %s" % (path, v1, v2, want))
    g = {"messages": 2, "ar": 2, "actions[9]": 2}            # the two Gets: baseline requests (AR) of action 9, no ME counter
    cmp_("page.attaches", d1["page"]["attaches"], d2["page"]["attaches"], 2)
    cmp_("page.created_s", d1["page"]["created_s"], d2["page"]["created_s"], d1["page"]["created_s"])
    for k in ("messages", "ar", "ak", "neither", "extended", "errors"):
        cmp_("down." + k, d1["down"][k], d2["down"][k], 2 * d1["down"][k] - g.get(k, 0))
    for i, v in enumerate(d1["down"]["actions"]):
        cmp_("down.actions[%d]" % i, v, d2["down"]["actions"][i], 2 * v - g.get("actions[%d]" % i, 0))
    for k in ("resets", "uploads"):
        cmp_("mib." + k, d1["mib"][k], d2["mib"][k], 2 * d1["mib"][k])
    for cls, row in d1["me"].items():
        for op in ("create", "delete", "set"):
            cmp_("me.%s.%s" % (cls, op), row[op], d2["me"][cls][op], 2 * row[op])
    for k in ("messages", "ak", "errors"):
        n += 1
        if d2["up"][k] < d1["up"][k]:
            d.append("up.%s: the second %s < the first %s (the restore lost counts)" % (k, d2["up"][k], d1["up"][k]))
    log = open(os.path.join(work, "restart2.syslog"), errors="replace").read() if \
        os.path.isfile(os.path.join(work, "restart2.syslog")) else ""
    n += 1
    if "The OMCI counters continue from the previous omcid in this boot (omcid 2 of this boot" not in log:
        d.append("the second omcid's syslog has no 'The OMCI counters continue' line")
    if not d1["down"]["messages"]:
        d.append("BROKEN: the first omcid counted no downstream message (nothing to continue)")
    return {"diffs": d, "compared": n, "first_down": d1["down"]["messages"], "second_down": d2["down"]["messages"],
            "attaches": d2["page"]["attaches"]}


def verdicts(out):
    """the FAIL lines of one session's result"""
    f = []
    s = out.get("session")
    rs = out.get("restart")
    if rs:
        f += ["%s restart: %s" % (s, d_) for d_ in rs["diffs"]]
        if not rs["compared"]:
            f.append("%s restart: nothing compared" % s)
    for e in out.get("equiv", []):
        if not e["mes"]:
            f.append("%s equiv %s: nothing compared" % (s, e["at"]))
        f += ["%s equiv %s: %s" % (s, e["at"], d) for d in e["diffs"]]
    p = out.get("property")
    if p:
        f += ["%s property: %s" % (s, v) for v in p["violations"]]
        if not p["checkpoints"]:
            f.append("%s property: no checkpoint" % s)
    for c in out.get("consumers", []):
        f += ["%s consumers %s: %s" % (s, c["at"], d) for d in c["diffs"]]
    fc = out.get("facts")
    if fc:
        f += ["%s facts: %s" % (s, d) for d in fc["diffs"]]
        if not fc["checkpoints"]:
            f.append("%s facts: no checkpoint" % s)
    e = out.get("events")
    if e:
        f += ["%s events: %s" % (s, d) for d in e["diffs"]]
        if not e["records"]:
            f.append("%s events: no ring record compared" % s)
    r = out.get("race")
    if r:
        if r["torn"] or r["one_call_bad"] or r["stalls"] or not r["alive"] or r["pipe_md_bad"] or r.get("pipe_inflight_bad"):
            f.append("%s race: %s" % (s, json.dumps(r)))
        if r["iterations"] >= 4 and not r.get("pipe_inflight"):
            f.append("%s race: BROKEN: no pipe request was sent in flight across a reset" % s)
    pg = out.get("paging")
    if pg:
        f += ["%s paging: %s" % (s, d) for d in pg["diffs"]]
    sc = out.get("scenario")
    if sc:
        f += ["%s scenario: %s" % (s, v) for v in sc["violations"]]
        if sc["vacuous_steps"]:
            f.append("%s scenario: BROKEN steps (no content change): %s" % (s, sc["vacuous_steps"]))
    sk = out.get("stuck")
    if sk:
        if sk["alive"]["verdicts"] or sk["slow"]["verdicts"] or sk["recover"]["verdicts"]:
            f.append("%s stuck: a verdict on a live omcid: %s" % (s, json.dumps({k: sk[k]["verdicts"] for k in
                                                                              ("alive", "slow", "recover")})))
        if not sk["slow"]["answered"]:
            f.append("%s stuck: BROKEN: the slow phase answered nothing (it measured no slow-but-alive omcid)" % s)
        for h in ("hang", "hang2"):
            if not sk[h]["line"] or "verdict=A" not in sk[h]["line"] or sk[h]["verdict_after_s"] > 45:
                f.append("%s stuck: %s: no verdict A within 45 s of SIGSTOP (%s)" % (s, h, sk[h]))
        if not sk.get("alive_after"):
            f.append("%s stuck: the daemon did not survive the stops" % s)
    r1_ = out.get("r1")
    if r1_:
        st = r1_.get("ubusd_stopped")
        if not isinstance(st, dict) or st["answered"] != st["sets"] or not st["cli_md_after_cont_ok"]:
            f.append("%s r1: %s" % (s, json.dumps(st)))
        elif not any(v > 0 for v in st["dropped"].values()):
            f.append("%s r1: ubusd stopped yet nothing was dropped (the drop path did not run): %s" % (s, json.dumps(st)))
        lz = r1_.get("lazy_subscriber", {})
        if lz.get("answered") != lz.get("sets"):
            f.append("%s r1 lazy subscriber: %s" % (s, lz))
    if out.get("exit") not in (255, None):
        f.append("%s: omcid exit %s" % (s, out.get("exit")))
    return f


def selftest():
    bad = []
    golden = os.path.join(TOP, "src", "omcid", "test", "fixtures", "cli", "stock2_cli_pptp.txt")
    steps = cli_xdiff.read_golden(golden)
    megs = [(r, rep) for r, rep, _tx in steps if r.startswith(b"meg ") and rep and b"Class ID" in rep]
    if not megs:
        bad.append("no meg reply in the golden file")
    for r, rep in megs[:20]:
        m = parse_meg(rep.decode("latin-1"))
        w = r.split()
        if m.get("class") != int(w[1], 0) or m.get("inst") != int(w[2], 0) or not m["attrs"]:
            bad.append("parse_meg %r" % r)
    mds = [rep for r, rep, _tx in steps if r.strip() == b"md" and rep]
    if mds:
        rows, found = parse_md(mds[0].decode("latin-1"))
        if found != len(rows) or not rows:
            bad.append("parse_md: %s rows, Found %s" % (len(rows), found))
    t = ("Class ID    = 2 (ONU data)\nInstance ID = 0\nUpload      = yes\nAlarms      = -\n" + DASH + "\n" +
         " 0 MIB data sync                 1b UINT RW---------\n   0x05 (5)\n" + DASH + "\nR - Readable  ...\nerrorcode=0\n")
    m = parse_meg(t)
    if m["attrs"].get(1, {}).get("raw") != "05" or m["attrs"][1]["props"] != "RW---------":
        bad.append("parse_meg synthetic: %r" % m)
    if len(split_megs(t + t.replace("= 0\n", "= 1\n", 1))) != 2:
        bad.append("split_megs")
    p = Property()
    me = lambda v: [{"class": 2, "inst": 0, "upload": "yes", "alarms": None, "attrs": {"1": {"raw": v}}}]
    p.points = [(0, 1, 0, me("00")), (1, 1, 1, me("05")), (2, 2, 0, me("00")), (3, 2, 1, me("07"))]
    if p.verdict()["violations"]:
        bad.append("property: a clean sequence flagged")
    p.points = [(0, 1, 0, me("00")), (1, 1, 1, me("05")), (2, 1, 0, me("00")), (3, 1, 1, me("07"))]
    if not p.verdict()["violations"]:
        bad.append("property: a repeated name with another MIB not flagged")
    p.volatile = {(2, "1")}
    if p.verdict()["violations"]:
        bad.append("property: a volatile attribute not excluded")
    # W897: det_refusals counts a TRANSMITTED refused answer only — never a held one (DROPPED, with or without INTERNAL)
    ak = lambda tci, act, cls, res: bytes([tci >> 8, tci & 255, 0x20 | act, 0x0a, cls >> 8, cls & 255, 0, 1, res]) + bytes(31)
    recs = [(0, 0, 0, 48, bytes([0x10, 1, 0x49, 0x0a, 1, 0, 0, 1, 0x80]) + bytes(31)),   # a request (downstream)
            (1, 1, 0, 44, ak(0x1001, 9, 256, 5)),                                         # sent, refused -> counted
            (2, 1, 0x30, 44, ak(0xfe01, 9, 65500, 4)),                                    # held (an rmr injection) -> not
            (3, 1, 0x10, 44, ak(0x1002, 9, 256, 5)),                                      # dropped by a rule -> not
            (4, 1, 0x08, 44, ak(0x1003, 8, 256, 3)),                                      # sent, rewritten, refused -> counted
            (5, 1, 0, 44, ak(0x1004, 8, 256, 0)),                                         # success -> not
            (6, 1, 0, 44, ak(0x1005, 8, 256, 6))]                                         # busy -> not
    if [r[0] for r in det_refusals(recs)] != [1, 4]:
        bad.append("det_refusals: %s (want records 1 and 4: transmitted refusals only)" % det_refusals(recs))
    # TASKS #672 (W970 §2.2): the Service Map checker — the empty document (W972's no-op answer) and every hand-written fixture
    # pass; each mutant of a fixture must fail
    empty = {"tool": "service_map", "v": 1, "pid": None, "mib_gen": None, "compiled_ms": None, "router_point": None, "lan": None,
             "untagged": None, "double_tagged": None, "service_check": None, "not_run": [], "not_run_more": 0, "services": [], "tconts": [], "local": {"untag": None, "tvlan": [], "mgmt_vid": None, "mgmt_delivered": None,
                                                         "mgmt_placed": None, "mgmt_why": None, "mgmt_reason": None, "refused": []},
             "overlay": [], "conflicts": [], "unknown": [], "updated_s": None}
    if service_map_problems(empty):
        bad.append("service_map: the empty document refused: %s" % service_map_problems(empty))
    fxdir = os.path.join(TOP, "tests", "fixtures", "service_map")
    fxs = sorted(f for f in os.listdir(fxdir) if f.endswith(".json")) if os.path.isdir(fxdir) else []
    for f in fxs:
        with open(os.path.join(fxdir, f)) as fh:
            fx = json.load(fh)
        if service_map_problems(fx):
            bad.append("service_map: fixture %s refused: %s" % (f, service_map_problems(fx)))
    base = json.loads(json.dumps(empty))
    if fxs:
        with open(os.path.join(fxdir, fxs[0])) as fh:
            base = json.load(fh)
    muts = [("no unknown", lambda d: d.pop("unknown")), ("extra member", lambda d: d.update(extra=1)),
            ("no header updated_s", lambda d: d.pop("updated_s")), ("pid not an integer", lambda d: d.update(pid="1")),
            ("tool", lambda d: d.update(tool="model")), ("services not a list", lambda d: d.update(services={})),
            ("local without tvlan", lambda d: d["local"].pop("tvlan")),
            ("local without refused", lambda d: d["local"].pop("refused")),   # W1010
            ("local without mgmt_reason", lambda d: d["local"].pop("mgmt_reason")),   # TASKS #732
            ("mgmt_reason not a code", lambda d: d["local"].update(mgmt_why="in force", mgmt_reason="carried by bp:0x1102")),
            ("mgmt_reason without why", lambda d: d["local"].update(mgmt_why=None, mgmt_reason="in_force")),
            ("overlay op", lambda d: d.update(overlay=[{"op": "edit", "class": 171, "inst": 1, "attr": 6, "rule": "R4",
                                                         "note": ""}]))]
    if base["services"]:
        muts += [("delivered", lambda d: d["services"][0].update(delivered="maybe")),
                 ("service without gems", lambda d: d["services"][0].pop("gems")),
                 ("repeated id", lambda d: d["services"].append(dict(d["services"][0]))),
                 ("us router_vid", lambda d: d["services"][0].update(us=[{"router_vid": "ten", "olt_vid": 10, "pcp": None}])),
                 ("gem_ports not gems", lambda d: d["services"][0]["gem_ports"].pop()),
                 ("gem without tcont", lambda d: d["services"][0]["gem_ports"][0].pop("tcont")),
                 ("pbit 8", lambda d: d["services"][0]["gem_ports"][0].update(pbits=[8])),
                 ("rate not a number", lambda d: d["services"][0]["gem_ports"][0].update(rate_up={"cir": "1", "pir": 2})),
                 ("no absent_uni", lambda d: d["services"][0].pop("absent_uni")),
                 ("absent_uni not a boolean", lambda d: d["services"][0].update(absent_uni="no")),
                 ("ds vid a word", lambda d: d["services"][0].update(ds=[{"olt_vid": "every", "router_vid": 10}])),
                 ("no stacked", lambda d: d["services"][0].pop("stacked")),   # W1451 QQ2
                 ("stacked without tpid", lambda d: d["services"][0].update(
                     stacked=[{"router_outer": None, "olt_outer": 1001, "inner": "any"}])),
                 ("stacked olt_outer a word", lambda d: d["services"][0].update(
                     stacked=[{"router_outer": 35, "olt_outer": "x", "inner": "any", "tpid": 33024}])),
                 ("stacked owner's form without its outer", lambda d: d["services"][0].update(   # W1451 QQ3
                     stacked=[{"router_outer": None, "olt_outer": None, "inner": 2132, "tpid": 33024}])),
                 ("stacked owner's form, inner any", lambda d: d["services"][0].update(
                     stacked=[{"router_outer": 200, "olt_outer": None, "inner": "any", "tpid": 33024}])),
                 ("us ethertype unknown", lambda d: d["services"][0].update(
                     us=[{"router_vid": "untagged", "olt_vid": 100, "pcp": None, "ethertype": "ip"}])),
                 ("us ethertype null", lambda d: d["services"][0].update(
                     us=[{"router_vid": "untagged", "olt_vid": 100, "pcp": None, "ethertype": None}])),
                 ("us extra member", lambda d: d["services"][0].update(
                     us=[{"router_vid": "untagged", "olt_vid": 100, "pcp": None, "ety": 2}]))]
        mcs = [i for i, x in enumerate(base["services"]) if x.get("mc")]
        if mcs:
            k = mcs[0]
            muts += [("multicast without igmp", lambda d: d["services"][k].update(igmp=None)),
                     ("igmp without groups", lambda d: d["services"][k]["igmp"].pop("groups")),
                     ("igmp version a word", lambda d: d["services"][k]["igmp"].update(version="v2"))]
    muts += [("no tconts", lambda d: d.pop("tconts")),
             ("tcont without alloc_id", lambda d: d.update(tconts=[{"inst": 2, "gems": []}]))]
    for name, fn in muts:
        d = json.loads(json.dumps(base))
        fn(d)
        if not service_map_problems(d):
            bad.append("service_map: mutant %r passed" % name)
    # profile_export_doc's changes against the status document's cells[] (W1334 part R3b: it read presented[], which leaves
    # the document with part O9 — then every change compared with nothing): a stand-in daemon on the tree's persona.json
    # fixture, its export one change of vendor_id
    try:
        pe = json.load(open(os.path.join(TOP, "tests", "persona_cells", "persona.custom.json")))["persona"]
    except (OSError, ValueError, KeyError) as e:
        bad.append("profile_export: the persona fixture cannot be read (%s)" % e)
        pe = None
    if pe is not None:
        vid = next((r["in_force"]["value"] for r in pe.get("cells") or [] if r.get("id") == "vendor_id"), None)

        class Lv:
            def __init__(self, persona, to):
                self.persona, self.to = persona, to

            def call(self, m, args=None):
                if m == "status":
                    return {"config": "uci", "persona": self.persona}
                return {"device": {"name": "x_a", "evidence": "provisional", "model": "x_a"}, "model": {"id": "x_a"},
                        "based_on": {"name": self.persona.get("name"), "key": (self.persona.get("base") or {}).get("key"),
                                     "label": None}, "changes": [{"field": "vendor_id", "from": "XXXX", "to": self.to}]}
        nocells = {k: v for k, v in pe.items() if k != "cells"}
        for what, lv, want in (("the value in force", Lv(pe, vid), False), ("another value", Lv(pe, "ZZZZ"), True),
                               ("a persona without cells[]", Lv(nocells, vid), True)):
            got = bool(profile_export_doc(lv, "selftest"))
            if vid is None or got != want:
                bad.append("profile_export: a change to %s %s" % (what, "passed" if want else "failed"))
    print("api_xdiff selftest: %d problem(s)%s" % (len(bad), ": " + "; ".join(bad) if bad else ""))
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--ours", default=os.path.join(TOP, "build", "mips", "omcid_xdiff"))
    ap.add_argument("--stock2", default=os.path.join(REPO, "unpacked/stock2/rootfs"))
    ap.add_argument("--cc", default=os.path.join(REPO, "openwrt-build/openwrt/staging_dir/"
                                                 "toolchain-mips_24kc_gcc-15.3.0_musl/bin/mips-openwrt-linux-gcc"))
    ap.add_argument("--image-root", default=IMAGE_ROOT, help="the OpenWrt rootfs whose ubusd and ubus CLI run (R6)")
    ap.add_argument("--abi-dir", default=os.path.join(REPO, "port_scoping", "oracle_751"))
    ap.add_argument("--session", action="append", default=[])
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--checks", default="equiv,property,events,race,latency,r1,scenario")
    ap.add_argument("--race-iters", type=int, default=100)
    ap.add_argument("--max-frames", type=int, default=0)
    ap.add_argument("--mutants", action="store_true")
    ap.add_argument("--only", default="")
    ap.add_argument("--work", default="")
    ap.add_argument("--json", default="")
    ap.add_argument("--selftest", action="store_true")
    x = ap.parse_args()
    if x.selftest:
        return selftest()
    for p in (x.ours, x.cc, os.path.join(x.image_root, "sbin/ubusd"), os.path.join(x.stock2, ox.OMCID)):
        if not os.path.exists(p):
            broken("missing %s" % p)
    ox.check_ours_elf(x.ours)
    work = os.path.realpath(x.work) if x.work else tempfile.mkdtemp(prefix="apixd.", dir="/tmp")
    os.makedirs(work, exist_ok=True)
    build = ox.Build(x.cc, os.path.join(work, "build"))
    abi = ox.load_abi(x.abi_dir)
    checks = set(x.checks.split(","))
    results = []
    if x.mutants:
        survived = []
        for mid, path, needle, repl, chk in MUTANTS:
            if x.only and mid not in x.only.split(","):
                continue
            mx = types.SimpleNamespace(**vars(x))
            mx.ours = build_mutant(x, mid, path, needle, repl, work)
            mx.race_iters = 12
            sw = os.path.join(work, "m_" + mid)
            os.makedirs(sw, exist_ok=True)
            # (TASKS #632 N2.7: --session NAME runs the mutants on that session; default the hand feed, which carries refusals
            # around a MIB reset since W836 — HAND_DET: the detector mutants need them)
            out = check_session(mx, x.session[0] if x.session else "hand", {chk}, sw, build, abi)
            f = verdicts(out)
            caught = bool(f)
            print("MUTANT %-18s %s %s" % (mid, "caught by" if caught else "SURVIVED", (f[0][:160] if f else "")), flush=True)
            results.append({"mutant": mid, "check": chk, "caught": caught, "first": f[:3]})
            if not caught:
                survived.append(mid)
        print("api_xdiff: %d of %d mutants caught" % (len(results) - len(survived), len(results)))
        if x.json:
            json.dump(results, open(x.json, "w"), indent=1)
        return 1 if survived else 0
    sessions = x.session or (CORPUS + ["hand"] if x.all else ["hand"])
    allf = []
    for s in sessions:
        sw = os.path.join(work, re.sub(r"[^A-Za-z0-9_.-]", "_", s))
        os.makedirs(sw, exist_ok=True)
        t0 = time.monotonic()
        if "identmatrix" in checks:
            out = ident_matrix_run(x, s, sw, build)
            f = ["%s identmatrix: %s" % (s, v) for v in out["identmatrix"]["diffs"]]
        else:
            out = check_session(x, s, checks, sw, build, abi)
            f = verdicts(out)
        out["wall_s"] = round(time.monotonic() - t0, 1)
        out["fails"] = f
        results.append(out)
        allf += f
        print("SESSION %s: %d failure(s), %.0f s" % (s, len(f), out["wall_s"]), flush=True)
        for l in f[:20]:
            print("  FAIL " + l, flush=True)
        if x.json:
            json.dump(results, open(x.json, "w"), indent=1, default=str)
    if not x.work:
        shutil.rmtree(work, ignore_errors=True)
    print("api_xdiff: %d session(s), %d failure(s)" % (len(results), len(allf)))
    return 1 if allf else 0


if __name__ == "__main__":
    sys.exit(main())
