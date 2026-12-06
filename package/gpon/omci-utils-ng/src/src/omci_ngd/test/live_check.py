#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""live_check.py — the live sampler's contract checks outside the daemon (TASKS #498 phase 1).

    live_check.py golden --unit <build/host/ngd_live_test> --work <dir>
        the registry's ids (ngd_live_test --ids) == status_schema_v1.json tools.live.m, in order; documents rendered by the
        REAL renderer (ngd_live_test --emit) validate against the golden schema with credential canaries; the stripper keeps
        a `live` document whole (every field diagnostic) and removes live_inv's cmdline (personal) and the text of its
        cmdline_credentials (class secret, TASKS #521) — the latter in the consent mode (--keep-personal) too.
    live_check.py rpc --plugin <luci.gpon> --root <rootfs with usr/bin/ucode> [--qemu qemu-mips-static] --work <dir>
                  [--mutants]
        luci.gpon's LIVE block, the WHOLE plugin loaded by the TARGET's ucode under qemu (-cpu 34Kf), its `require('ubus')`
        replaced by test/fake_ngd_ubus.uc (a scripted omci_ngd object per case, <case>/ngd.json; none = no ubusd) and its
        LIVE_DIR pointed at the case's directory: omci_ngd's object is the ONE source (W909, DESIGN_658 D1 / D3 — the plugin
        read omci_ngd's files beside an object-less daemon until then, and answered an OBJECT form of live_get): the steady
        poll, a page open followed through omci_ngd's pages (FAST and SLOW, the doc counts, no hole), no cursor, a cursor
        behind / beyond the newest, an empty ring, another daemon mid-way, a `more` that never ends (bounded), the versioned
        inventory, events_get (events + the SLOW sample with watch false); without the object (no ubusd, status 3 / 4) every
        method says not_running whatever files lie in LIVE_DIR; software_get from a fake root; no process started by the
        block (static) and no live.want written (the call is the heartbeat).
        --mutants: each mutation of the block must make its NAMED check fail (the unmutated block passes first).
Every check is named "golden.*" / "rpc.*"; test/mutate.py (kind "livegold") keys on the golden ones.
rc 0 pass · 1 a check failed (or a mutant survived) · 2 BROKEN PROBE (no ucode/qemu/root, a block marker missing)
LIMITS: rpc runs the plugin's methods directly (M.live_get.call), not through rpcd/ubus — the ACL entry is checked as text;
the omci_ngd object is a MODEL of the daemon's window and reply (the real daemon behind the real plugin: live_sbx.py lv_rpcd).
"""
import argparse, json, os, re, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
for _d in (os.path.join(HERE, "..", "..", "common"), os.path.join(os.getcwd(), "src", "common")):
    if os.path.isfile(os.path.join(_d, "status_check.py")):
        sys.path.insert(0, _d)
        break
import status_check as SC  # noqa: E402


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

CANARIES = ["GOICANARY77", "PWCANARY42"]
FAILS, PASSES = [], []


QUIET = [False]                                   # a mutant's run: its (expected) failures are not printed as FAIL lines


def check(name, cond, detail=""):
    (PASSES if cond else FAILS).append(name)
    if QUIET[0]:
        return cond
    print("%s %s%s" % ("ok  " if cond else "FAIL", name, (" -- " + str(detail)[:600]) if (detail and not cond) else ""))
    return cond


def safe_work(d):
    d = os.path.realpath(d)
    if d.count("/") < 3:
        print("live_check: BROKEN PROBE: --work too shallow: %s" % d)
        sys.exit(2)
    if os.path.isdir(d):
        shutil.rmtree(d)
    os.makedirs(d)
    return d


# ------------------------------------------------------------------------------------------------ golden
# W653 §2.1: gtcag's fields in its order (physical_equipment_error, always 0, has no row); the first 14 are latch-backed
GA_FIELDS = ["sig_fail", "sig_degrade", "loss_of_signal", "loss_of_gem_frame", "gem_frame_starvation", "loss_of_gtc_frame",
             "loss_of_gtc_superframe", "ploam_rx_error", "ploam_rx_buffer_error", "ploam_tx_buffer_error", "counter_overflow",
             "plen_warning", "plen_error", "loss_of_allocation", "ploam_dis", "ploam_dact", "ploam_mis", "ploam_mem", "ploam_suf"]
# the four whose name carries "frame" (a key word status_check refuses) are published under their DSISTAT_1 latch bit's name
GA_ID = {"loss_of_gem_frame": "gem_lof", "gem_frame_starvation": "gem_stv", "loss_of_gtc_frame": "gtc_lof",
         "loss_of_gtc_superframe": "gtc_lsf"}


def golden(a):
    work = safe_work(a.work)
    ids = subprocess.run([a.unit, "--ids"], capture_output=True, text=True).stdout.split()
    schema_ids = list(SC.SCHEMA["tools"]["live"]["m"])
    check("golden.ids_equal_schema", ids and ids == schema_ids, (ids, schema_ids))
    sids = subprocess.run([a.unit, "--slow-ids"], capture_output=True, text=True).stdout.split()
    check("golden.slow_ids_equal_schema", sids and sids == list(SC.SCHEMA["tools"]["live_slow"]["m"]) and set(sids) <= set(ids),
          sids)
    # DESIGN §12 + §16 + §16b (+ pe.view_us, orchestrator 2026-09-30; pe.4/pe.5, W629/TASKS #540) + §17.2: the ids the contract names
    want = ["cpu.util_pm", "cpu.load1_x100", "cpu.ctxt_hz", "cpu.irq_hz", "mem.avail_kb", "mem.free_kb", "mem.cached_kb",
            "mem.shmem_kb", "net.conntrack", "pon.state", "pon.prev_state", "live.sample_us", "pon.los", "pon.lol",
            "optic.rx_nw", "optic.tx_nw", "optic.tx_on", "optic.bias_ua", "optic.mod_ua", "optic.laser_c100", "soc.die_c100",
            "optic.vcc_mv", "uni.link", "uni.duplex", "uni.rx_kbps", "uni.tx_kbps", "uni.rx_pps", "uni.tx_pps"] + \
        ["irq.%s_hz" % n for n in ("gtc_ds", "gtc_us", "fsqm", "tmu", "link", "config", "pma_rx", "pma_tx", "timer")] + \
        ["gtc.hec_corr_ps", "gtc.hec_uncorr_ps", "gtc.bip_ps", "gtc.fec_corr_ps", "gtc.fec_uncorr_ps", "gtc.drop_ps", "gtc.eqd",
         "psm.state", "pe.busy_pm"] + ["pe.%d.busy_pm" % p for p in range(6)] + ["pe.pool_free", "pe.view_us"] + \
        ["iqm.q%d_pps" % i for i in range(9)] + ["iqm.occ", "iqm.drop_ps", "tmu.occ", "tmu.free_pdu", "tmu.drop_ps", "pe.health",
                                                "sce.exc_lost_ps", "sce.discard_ps"] + \
        ["gem.%d.%s_kbps" % (i, d) for i in range(16) for d in ("rx", "tx")] + \
        ["cpu.irq_pm", "uni.speed_mbps", "pon.us_grant_kbps", "pon.us_alloc_ps"] + \
        ["irq.%s.%s" % (n, k) for n in ("gtc_ds", "gtc_us", "tmu", "link", "config") for k in ("max_us", "cpu_pm")] + \
        ["tse.%d.busy_pm" % n for n in range(6)] + \
        ["fsqm.peak_used", "fsqm.min_free", "fsqm.pool", "fsqm.peak_state", "fsqm.t4u_irqs", "alarm.any"] + \
        ["alarm." + GA_ID.get(f, f) for f in GA_FIELDS] + ["alarm.%s.sets" % GA_ID.get(f, f) for f in GA_FIELDS[:14]] + \
        ["alarm.sets", "alarm.latch_resets"] + ["cpu.util0_pm", "cpu.util1_pm"] + \
        ["pon.tree_us_pm", "pon.tree_us_max_pm", "pon.tree_us_class"] + \
        ["pon.tree_us_mean_pm", "pon.own_ds_kbps", "pon.mc_ds_kbps", "pon.tree_ds_pm", "pon.tree_ds_max_pm", "pon.sweep_state"] + \
        ["pon.ds_ports", "pon.ds_ports_enc", "pon.us_refused_ps", "lane.rx_err_ps", "lane.loss_absorbed", "lane.loss_down"]
    # ^ DESIGN §17.2 (phase 5), then W638 (port_scoping/a4_specs/W638_measurable_gaps.md §12), then W659 (TASKS #546: W653's views,
    #   port_scoping/a4_specs/W659_546_sampler_rows.md), then #535's per-CPU rows (2026-10-07), then W1269's PON tree rows (TASKS #771),
    #   then W1436's shared-fibre rows (/proc/driver/onu/pon_load), then W1437 YL's owner rows
    check("golden.contract_ids", sorted(ids) == sorted(want), (sorted(set(want) - set(ids)), sorted(set(ids) - set(want))))
    r = subprocess.run([a.unit, "--emit", work], capture_output=True, text=True)
    if r.returncode != 0:
        print("live_check: BROKEN PROBE: --emit rc %d %s" % (r.returncode, r.stderr[-300:]))
        return 2
    for f, tool in (("live.json", "live"), ("live_fast.json", "live"), ("live_slow.json", "live_slow"), ("live_inv.json", "live_inv")):
        txt = open(os.path.join(work, f), encoding="latin1").read()
        errs = SC.validate_text(txt + ("" if txt.endswith("\n") else "\n"), tool, CANARIES)
        check("golden.schema:" + f, not errs, "; ".join(errs[:4]))
        d = json.loads(txt)
        if tool in ("live", "live_slow"):
            check("golden.strip_keeps:" + f, SC.strip_personal(d, tool) == d, "the stripper dropped part of a live document")
            n = len(d[tool]["t"])
            check("golden.aligned:" + f, n > 0 and all(len(v) == n for v in d[tool]["m"].values()), n)
        else:
            s = SC.strip_personal(d, tool)
            check("golden.strip_inv_cmdline", "cmdline" not in s["live_inv"] and s["live_inv"]["kernel"] == "6.12.94" and
                  "GOICANARY77" not in json.dumps(s), s)
            k = SC.strip_personal(d, tool, keep_personal=True)
            check("golden.strip_inv_secret_with_consent", "goi_config=*" in (k["live_inv"].get("cmdline") or "") and
                  "GOICANARY77" in txt and "GOICANARY77" not in json.dumps(k) and
                  (d["live_inv"].get("cmdline_credentials") or {}).get("secret") is True, k)
    return 0


# ------------------------------------------------------------------------------------------------ rpc
IDS = ["cpu.util_pm", "mem.avail_kb", "pon.state"]


def mkdoc(tool_seq, n, pid, tier="fast", period=1000, inv_seq=3, tool="live"):
    s0 = tool_seq - n + 1
    return {"schema": "omci-ng/1", "tool": tool, "version": "t", "pid": pid,
            tool: {"seq": tool_seq, "ring": "slow" if tool == "live_slow" else "fast", "tier": tier, "period_ms": period,
                   "inv_seq": inv_seq,
                   "cost": {"max_us": 1, "mean_us": 1, "ticks": 1}, "t": [1000 * (s0 + i) for i in range(n)],
                   "m": {k: [(s0 + i) * 10 + j for i in range(n)] for j, k in enumerate(IDS)},
                   "peak": {"id": ["gem.1.tx_kbps"], "v": [93512], "t_ms": [123456], "win_ms": [1000]}},
            "uptime_s": 1, "updated_s": 2}


def sdoc(seq, n, pid):
    return mkdoc(seq, n, pid, "slow", 60000, tool="live_slow")


def ix(pid, seq, tail0, slow_seq=0, slow_tail0=0, tier="f"):
    return "live1 %d %d %d 3 %s %d %d %d\n" % (pid, seq, tail0, tier, 1000 if tier == "f" else 60000, slow_seq, slow_tail0)


TAILD = mkdoc(120, 16, 7)
FASTD = mkdoc(118, 118, 7)
STAILD, SLOWD = sdoc(1500, 16, 7), sdoc(1500, 1440, 7)
PPROOT = {"etc/openwrt_release": "DISTRIB_ID='OpenWrt'\nDISTRIB_RELEASE='SNAPSHOT'\nDISTRIB_REVISION='r1-abc'\n",
          # TASKS #657 D1: the vendor's image_version is not ours any more — present here (an older image's), never read
          "proc/sys/kernel/osrelease": "6.12.94\n", "opt/lantiq/image_version": "peterpon-r600\n",
          # W909 (TASKS #658 D3): the IOP version is the release file's; a falcon.sh beside it (an older image's) is never read
          "etc/peterpon_release": 'PETERPON_NAME="Peter-Pon"\nPETERPON_REVISION="r1"\nPETERPON_IOP_VERSION="Final_v2021_12_28_c2 / 2026.08.14"\n',
          "lib/falcon.sh": "#!/bin/sh\nfalcon_version_get() {\n\techo \"not-this-one\"\n}\n",
          "proc/uptime": "12345.67 100.00\n", "proc/modules": "mod_onu 1234 0 - Live 0x0\nmod_optic 99 1 mod_onu, Live 0x0\n",
          "lib/apk/db/installed": "C:x\nP:omci-utils-ng\nV:1.2-r3\nA:mips\n\nP:luci-app-gpon\nV:2026.09.30\n\n"}

INV = {"schema": "omci-ng/1", "tool": "live_inv", "version": "t", "pid": 7,
       "live_inv": {"inv_seq": 3, "kernel": "6.12.94", "cmdline": "mem=63M", "start_uptime_s": 1, "mem_total_kb": 61440,
                    "cpu_model": "MIPS 34Kc V5.6", "bogomips_x100": 26542}, "uptime_s": 1, "updated_s": 2}

# (case, files {name: doc|text|None}, method, args). W909: a file in a case's files is one the plugin must NOT read (omci_ngd
# writes none of them any more; a dead daemon's last ones are never served)
CASES = [
    ("absent", {"live_tail.json": mkdoc(120, 16, 7), "live_now.json": mkdoc(120, 1, 7)}, "live_get", {"since": 0}),
    ("inv_absent", {"live_inv.json": INV}, "inventory_get", {}),
    # the About / Realtime pages (orchestrator 2026-09-30): a fake root
    ("software", {"@root": PPROOT}, "software_get", {}),
    # W900 (TASKS #657 C1 / C3): omci_ngd's object (test/fake_ngd_ubus.uc, "@ngd" = its spec)
    ("u_steady_raw", {"@ngd": {"fast": [120, 120]}}, "live_get", {"since": 119}),
    ("u_nocursor_raw", {"@ngd": {"fast": [120, 120]}}, "live_get", {}),
    ("u_open_raw", {"@ngd": {"fast": [300, 300], "slow": [1500, 1440]}}, "live_get",
     {"since": -1, "slow": True, "slow_since": 0}),
    ("u_behind_raw", {"@ngd": {"fast": [120, 120]}}, "live_get", {"since": 110}),
    ("u_beyond_raw", {"@ngd": {"fast": [120, 120]}}, "live_get", {"since": 500}),
    ("u_slow_inc_raw", {"@ngd": {"fast": [120, 120], "slow": [1500, 1440]}}, "live_get",
     {"since": 119, "slow": True, "slow_since": 1498}),
    ("u_pid_change", {"@ngd": {"fast": [300, 300], "pid_after": [1, 99]}}, "live_get", {"since": 0}),
    ("u_more_forever", {"@ngd": {"fast": [120, 120], "more_forever": True}}, "live_get", {"since": 0}),
    ("u_empty_ring", {"@ngd": {"fast": [0, 0], "tier": "slow", "period_ms": 60000}}, "live_get", {"since": 0}),
    ("u_no_object", {"@ngd": {"status": 4}, "live_tail.json": mkdoc(120, 16, 7), "live_now.json": mkdoc(120, 1, 7)},
     "live_get", {"since": 110}),
    ("u_no_method_raw", {"@ngd": {"status": 3}, "live_now.json": mkdoc(120, 1, 7), "live_tail.json": TAILD}, "live_get",
     {"since": 119}),
    ("u_inv", {"@ngd": {"inv_doc": json.dumps(INV) + "\n"}, "live_inv.json": "{not json"}, [["inventory_get", {}],
                                                                                         ["inventory_get", {}]], None),
    ("u_inv_no_object", {"@ngd": {"status": 4}, "live_inv.json": INV}, "inventory_get", {}),
    ("u_events", {"@ngd": {"fast": [120, 120], "slow": [1500, 1440], "events_doc": "EVENTSDOC\n"}, "events.json": "FILE\n"},
     "events_get", {"slow": True}),
    ("u_events_noslow", {"@ngd": {"fast": [120, 120], "events_doc": "EVENTSDOC\n"}}, "events_get", {}),
    ("u_events_no_object", {"@ngd": {"status": 4}, "events.json": "EVFILE\n", "live_slow_tail.json": "SLOWFILE\n"},
     "events_get", {"slow": True}),
    # the assistant (src/assist/diagnose.uc collect, run TWICE on one connection): the newest 16 FAST and SLOW samples through the
    # object with watch: false; the SLOW tail held while slow_seq / pid are the same (the second run asks FAST only)
    ("u_assistant", {"@ngd": {"fast": [1500, 300], "slow": [1500, 1440], "now_s": 1501},
                     "@diagroot": {"proc/uptime": "1501.00 0.00\n", "proc/7/stat": "7 (omci_ngd) S\n"}}, "collect", {}),
]

UC = r'''
import { lsdir } from 'fs';
const RES = {};
for (let c in CASES) {
	let r;
	try {
		const M = loadfile(c[1])()['luci.gpon'];
		if (c[2] == 'collect') {
			const D = loadfile(c[3].diag)();
			const conn = loadfile(c[3].fake)()(c[3].dir).connect();
			r = [];
			for (let k = 0; k < 2; k++) {
				const inp = D.collect({ root: c[3].root, ubus: conn, no_trace: true });
				push(r, { live: inp.live, live_up: inp.live_up });
			}
		} else if (type(c[2]) == 'array') {
			r = [];
			for (let s in c[2]) {
				push(r, M[s[0]].call({ args: s[1] }));
				if (c[4])
					push(r, { files: lsdir(c[4] + '/usr/share/luci/menu.d') ?? [], tmp: lsdir(c[4] + '/tmp') ?? [] });
			}
		} else
			r = M[c[2]].call({ args: c[3] });
	} catch (e) { r = { exception: '' + e }; }
	RES[c[0]] = r;
}
print(sprintf("%J\n", RES));
'''


def raw_merge(r, since, slow_since):
    """W900: a RAW answer's documents merged as a client must merge them (in order; a sample at or below the newest held is
    an overlap; another daemon's document is ignored) -> ({tool: [seq…]}, {tool: docs counted}, values_ok); every sample's
    values are checked against mkdoc's rule"""
    held = {"live": since, "live_slow": slow_since}
    got, ndocs, ok = {"live": [], "live_slow": []}, {"live": 0, "live_slow": 0}, True
    for txt in r.get("docs") or []:
        try:
            d = json.loads(txt)
        except (ValueError, TypeError):
            ok = False
            continue
        tool = d.get("tool")
        if tool not in got or d.get("pid") != r.get("pid"):
            continue
        ndocs[tool] += 1
        sec = d[tool]
        n = len(sec["t"])
        for i in range(n):
            q = sec["seq"] - n + 1 + i
            ok &= sec["t"][i] == 1000 * q and all(sec["m"][k][i] == q * 10 + j for j, k in enumerate(IDS))
            if q > held[tool]:
                got[tool].append(q)
                held[tool] = q
    return got, ndocs, ok


def run_cases(a, block_src, full_src, work):
    """write every case's files and plugin copy, run them in ONE ucode process; returns ({case: result}, want files)"""
    return cases_result(work, cases_exec(a, cases_prep(block_src, full_src, work)))


def cases_prep(block_src, full_src, work):
    """run_cases' first third: every case's files, its plugin copy, the ucode script; returns the script path"""
    specs = []
    for name, files, method, args in CASES:
        d = os.path.join(work, name)
        os.makedirs(d)
        root = ""
        for fn, content in files.items():
            if fn == "@root":                      # a fake root for the About / Realtime methods (PP_ROOT)
                root = os.path.join(d, "root")
                for rel, txt in content.items():
                    os.makedirs(os.path.dirname(os.path.join(root, rel)), exist_ok=True)
                    open(os.path.join(root, rel), "w").write(txt)
                continue
            if fn == "@diagroot":                  # W900: the assistant's root (its proc/uptime and the daemon's /proc entry)
                for rel, txt in content.items():
                    os.makedirs(os.path.dirname(os.path.join(d, "diagroot", rel)), exist_ok=True)
                    open(os.path.join(d, "diagroot", rel), "w").write(txt)
                continue
            if fn == "@ngd":                       # W900: the case's omci_ngd object (test/fake_ngd_ubus.uc)
                open(os.path.join(d, "ngd.json"), "w").write(json.dumps(content))
                continue
            open(os.path.join(d, fn), "w").write(content if isinstance(content, str) else json.dumps(content) + "\n")
        src = full_src.replace(BLOCK_MARK[0] + block_src_orig(full_src) + BLOCK_MARK[1],
                               BLOCK_MARK[0] + block_src + BLOCK_MARK[1])
        pat = re.compile(r"^const LIVE_DIR = [^\n]*;$", re.M)
        if len(pat.findall(src)) != 1:
            print("live_check: BROKEN PROBE: the LIVE_DIR constant is not exactly once")
            sys.exit(2)
        src = pat.sub("const LIVE_DIR = %s;" % json.dumps(d), src)
        if src.count(UBUS_REQ) != 1:
            print("live_check: BROKEN PROBE: the plugin's require('ubus') is not exactly once")
            sys.exit(2)
        src = src.replace(UBUS_REQ, "omcid_ubus_mod = loadfile(%s)()(%s);" % (json.dumps(FAKE_UBUS), json.dumps(d)))
        pr = re.compile(r"^const PP_ROOT = [^\n]*;$", re.M)
        if len(pr.findall(src)) != 1:
            print("live_check: BROKEN PROBE: the PP_ROOT constant is not exactly once")
            sys.exit(2)
        src = pr.sub("const PP_ROOT = %s;" % json.dumps(root or os.path.join(d, "noroot")), src)
        pp = os.path.join(d, "luci.gpon")
        open(pp, "w").write(src)
        if method == "collect":
            args = {"diag": DIAG_UC, "fake": FAKE_UBUS, "dir": d, "root": os.path.join(d, "diagroot")}
        specs.append([name, pp, method, args, root])
    script = os.path.join(work, "t.uc")
    open(script, "w").write("'use strict';\nconst CASES = %s;\n%s" % (json.dumps(specs), UC))
    return script


def cases_exec(a, script):
    """run_cases' second third: the ONE ucode process (no output of ours: safe in a worker thread)"""
    ucode = os.path.join(a.root, "usr/bin/ucode")
    return subprocess.run([shutil.which(a.qemu), "-cpu", "34Kf", "-L", a.root] + qemu_target.args(a.root) + [ucode, "-L",
                           os.path.join(a.root, "usr/lib/ucode"), script], capture_output=True, text=True, timeout=300)


def cases_result(work, p):
    """run_cases' last third: the result line and the live.want files"""
    try:
        res = json.loads(p.stdout.strip().splitlines()[-1])
    except (ValueError, IndexError):
        print("live_check: BROKEN PROBE: ucode printed no result: %s %s" % (p.stdout[-500:], p.stderr[-800:]))
        sys.exit(2)
    def want(name):                            # written = present AND holding the time (a write moves the mtime)
        try:
            return re.fullmatch(r"\d+\n", open(os.path.join(work, name, "live.want")).read()) is not None
        except OSError:
            return False
    wants = {name: want(name) for name, _, m, _ in CASES if isinstance(m, (str, list))}
    def calls(name):
        try:
            return [json.loads(l) for l in open(os.path.join(work, name, "calls.jsonl"))]
        except OSError:
            return []
    wants["_calls"] = {name: calls(name) for name, _, _, _ in CASES}
    wants["_texts"] = {name: {fn: (c if isinstance(c, str) else json.dumps(c) + "\n") for fn, c in files.items() if fn != "@root"}
                       for name, files, _, _ in CASES}
    return res, wants


BLOCK_MARK = ("// LIVE-BEGIN", "// LIVE-END")
UBUS_REQ = "omcid_ubus_mod = require('ubus');"
DIAG_UC = os.environ.get("NGD_DIAGNOSE_UC") or os.path.realpath(os.path.join(HERE, "..", "..", "assist", "diagnose.uc"))
FAKE_UBUS = os.path.join(HERE, "fake_ngd_ubus.uc")


def block_src_orig(full):
    i, j = full.find(BLOCK_MARK[0]), full.find(BLOCK_MARK[1])
    return full[i + len(BLOCK_MARK[0]):j]


def judge(res, wants, block):
    """every rpc.* check on one run; returns the names that failed"""
    fails = []

    def c(name, cond, detail=""):
        if not check(name, cond, detail):
            fails.append(name)
    r = res
    NR = {"error": "not_running"}
    c("rpc.absent_error", r["absent"] == NR and r["inv_absent"] == NR, (r["absent"], r["inv_absent"]))
    c("rpc.no_live_want", not any(v for k, v in wants.items() if not k.startswith("_")),
      [k for k, v in wants.items() if not k.startswith("_") and v])          # W900: the `live` call is the heartbeat
    sw = r["software"]
    c("rpc.software_get", sw.get("openwrt") == {"DISTRIB_ID": "OpenWrt", "DISTRIB_RELEASE": "SNAPSHOT", "DISTRIB_REVISION": "r1-abc"}
      and sw.get("kernel") == "6.12.94" and
      sw.get("iop_version") == "Final_v2021_12_28_c2 / 2026.08.14" and sw.get("uptime_s") == 12345 and
      sw.get("modules") == ["mod_onu", "mod_optic"] and sw.get("packages") == {"omci-utils-ng": "1.2-r3", "luci-app-gpon": "2026.09.30"}
      and set(sw) == {"openwrt", "kernel", "iop_version", "uptime_s", "modules", "packages"}, sw)   # TASKS #657 D1: no image_version
    c("rpc.no_process", not re.search(r"\b(popen|system|run|exec|static_info)\s*\(", block), "the LIVE block starts a process")
    # W909: omci_ngd's files are not read (the daemon writes none of them; a dead daemon's are not current)
    code = re.sub(r"//[^\n]*", "", block)
    c("rpc.no_live_files", not re.search(r"\bLIVE_DIR\b|live_(index|tail|fast|now|slow|slow_tail|inv)\.json|live_index\b|events\.json", code),
      sorted(set(re.findall(r"\bLIVE_DIR\b|live_(?:index|tail|fast|now|slow|slow_tail|inv)\.json|live_index\b|events\.json", code))))
    K = wants["_calls"]
    RAWKEYS = {"raw", "seq", "pid", "inv_seq", "tier", "period_ms", "docs"}
    u = r["u_steady_raw"]
    g, nd, ok = raw_merge(u, 119, 0)
    c("rpc.u_steady_raw", set(u) == RAWKEYS and u["seq"] == 120 and u["pid"] == 7 and g["live"] == [120] and nd["live"] == 1
      and ok and K["u_steady_raw"] == [{"m": "live", "args": {"since": 119}}], (u, K["u_steady_raw"]))
    u = r["u_nocursor_raw"]
    g, nd, ok = raw_merge(u, 0, 0)
    c("rpc.u_nocursor_newest_only", g["live"] == [120] and ok and K["u_nocursor_raw"] == [{"m": "live", "args": {}}],
      (K["u_nocursor_raw"], g))
    u = r["u_open_raw"]
    g, nd, ok = raw_merge(u, 0, 0)
    lv = [x for x in K["u_open_raw"] if x["m"] == "live"]
    c("rpc.u_page_open_follows_pages", set(u) == RAWKEYS and g["live"] == list(range(1, 301)) and
      g["live_slow"] == list(range(61, 1501)) and nd == {"live": 5, "live_slow": 8} and ok and len(lv) == 8 and
      lv[0]["args"] == {"since": 0, "slow": True, "slow_since": 0} and u["seq"] == 300,
      (nd, len(lv), [x["args"] for x in lv][:9], g["live"][:3], g["live"][-3:], len(g["live_slow"])))
    gb, _n, okb = raw_merge(r["u_behind_raw"], 110, 0)
    gy, _n, oky = raw_merge(r["u_beyond_raw"], 500, 0)
    c("rpc.u_behind_beyond", gb["live"] == list(range(111, 121)) and okb and gy["live"] == [] and oky and
      r["u_beyond_raw"].get("seq") == 120 and set(r["u_beyond_raw"]) == RAWKEYS, (gb, r["u_beyond_raw"].get("seq")))
    u = r["u_slow_inc_raw"]
    g, nd, ok = raw_merge(u, 119, 1498)
    c("rpc.u_slow_incremental", g == {"live": [120], "live_slow": [1499, 1500]} and nd == {"live": 1, "live_slow": 1} and ok and
      len(K["u_slow_inc_raw"]) == 1, (g, nd, K["u_slow_inc_raw"]))
    u = r["u_pid_change"]
    g, nd, ok = raw_merge(u, 0, 0)
    c("rpc.u_other_daemon_stops_paging", u.get("pid") == 7 and g["live"] == list(range(1, 65)) and len(u.get("docs") or []) == 1
      and len(K["u_pid_change"]) == 2, (u.get("pid"), len(u.get("docs") or []), len(K["u_pid_change"])))
    c("rpc.u_more_bounded", len(K["u_more_forever"]) == 16 and isinstance(r["u_more_forever"].get("docs"), list),
      len(K["u_more_forever"]))
    e = r["u_empty_ring"]
    ed = json.loads((e.get("docs") or ["{}"])[0])
    c("rpc.u_empty_ring", e.get("tier") == "slow" and set(e) == RAWKEYS and (ed.get("live") or {}).get("t") == [] and
      (ed.get("live") or {}).get("seq") == 0, e)
    c("rpc.u_no_object_not_running", r["u_no_object"] == NR and r["u_no_method_raw"] == NR and
      len(K["u_no_object"]) == 1 and len(K["u_no_method_raw"]) == 1, (r["u_no_object"], r["u_no_method_raw"]))
    iv = r["u_inv"]
    c("rpc.u_inventory_versioned", isinstance(iv, list) and len(iv) == 2 and iv[0] == INV["live_inv"] and iv[1] == INV["live_inv"]
      and [x["args"] for x in K["u_inv"]] == [{}, {"inv_seq": 3}] and r["u_inv_no_object"] == NR,
      (iv, K["u_inv"], r["u_inv_no_object"]))
    ev = r["u_events"]
    sl = json.loads(ev.get("slow") or "null") or {}
    c("rpc.u_events", ev.get("events") == "EVENTSDOC\n" and sl.get("tool") == "live_slow" and sl["live_slow"]["t"] == [1500000]
      and [x["m"] for x in K["u_events"]] == ["events", "live"] and K["u_events"][1]["args"].get("watch") is False and
      K["u_events"][1]["args"].get("slow") is True and r["u_events_noslow"] == {"events": "EVENTSDOC\n"} and
      [x["m"] for x in K["u_events_noslow"]] == ["events"], (ev, K["u_events"], r["u_events_noslow"]))
    c("rpc.u_events_no_object", r["u_events_no_object"] == {"events": None, "slow": None}, r["u_events_no_object"])
    a = r["u_assistant"] if isinstance(r["u_assistant"], list) else [{}, {}]
    ka = [x["args"] for x in K["u_assistant"]]
    lv0, up0 = a[0].get("live") or {}, a[0].get("live_up") or {}
    # TASKS #672: the assistant reads the FAST tail only (the SLOW minutes fed vlan.router_tags, deleted with the model)
    c("rpc.u_assistant_reads_object", lv0.get("state") == "fresh" and lv0.get("t") == [1000 * q for q in range(1485, 1501)] and
      not up0.get("slow") and a[1] == a[0] and
      ka == [{"watch": False}, {"since": 1484, "watch": False}, {"watch": False},
             {"since": 1484, "watch": False}], (lv0.get("state"), ka, a[0].get("exception") if isinstance(a[0], dict) else a))
    return fails


MUTANTS = [
    # (name, needle, replacement, the check that must fail)
    ("nocursor_reads_ring", "const cursor = since != null;", "const cursor = true;", "rpc.u_nocursor_newest_only"),
    ("explicit_zero_bounded", "const cursor = since != null;", "const cursor = since != null && since != 0;",
     "rpc.u_other_daemon_stops_paging"),
    # W900: omci_ngd's object, its pages followed; W909: the one source
    ("heartbeat_file_back", "\treturn live_ngd(live_seqarg(since), cursor, want_slow, slow_since);",
     "\t{ const hb = open(LIVE_DIR + '/live.want', 'w'); hb.write('1\\n'); hb.close(); }\n"
     "\treturn live_ngd(live_seqarg(since), cursor, want_slow, slow_since);", "rpc.no_live_want"),
    ("object_skipped", "\treturn live_ngd(live_seqarg(since), cursor, want_slow, slow_since);", "\treturn { error: 'not_running' };",
     "rpc.u_steady_raw"),
    ("pages_not_followed", "n < LIVE_PAGES_MAX && (R.more === true || R.slow_more === true)", "n < LIVE_PAGES_MAX && false",
     "rpc.u_page_open_follows_pages"),
    ("pages_bound_low", "const LIVE_PAGES_MAX = 16;", "const LIVE_PAGES_MAX = 6;", "rpc.u_page_open_follows_pages"),
    ("fast_cursor_wrong", "b.since = fmore ? fseq : R.seq;", "b.since = R.seq;", "rpc.u_page_open_follows_pages"),
    ("slow_only_call_keeps_fast_dup", "if (fmore || R.seq != b.since) {", "if (true) {", "rpc.u_page_open_follows_pages"),
    ("slow_cursor_stale", "sseq = live_doc_seq(R.docs[1], 'live_slow') ?? sseq;", "sseq = sseq;", "rpc.u_page_open_follows_pages"),
    ("other_daemon_mixed", "if (!x.reply || !live_ok(x.reply) || x.reply.pid != pid)", "if (!x.reply || !live_ok(x.reply))",
     "rpc.u_other_daemon_stops_paging"),
    # W909: a dead daemon's files must never come back as an answer
    ("files_back", "\tif (!live_ok(R))\n\t\treturn { error: 'not_running' };",
     "\tif (!live_ok(R)) {\n\t\tconst t = readfile(LIVE_DIR + '/live_now.json');\n\t\treturn t ? { raw: true, seq: 120, pid: 7, docs: [ t ] } : { error: 'not_running' };\n\t}",
     "rpc.u_no_object_not_running"),
    ("inventory_unversioned", "(inv_held != null) ? { inv_seq: inv_held_seq } : {}", "{}", "rpc.u_inventory_versioned"),
    ("events_watching", "{ slow: true, slow_since: 2147483647, watch: false }", "{ slow: true, slow_since: 2147483647 }",
     "rpc.u_events"),
    ("events_slow_from_fast_doc", "length(s.docs) > 1 && type(s.docs[1]) == 'string') ? s.docs[1] : null;",
     "length(s.docs) > 1 && type(s.docs[1]) == 'string') ? s.docs[0] : null;", "rpc.u_events"),
    ("events_file_back", "e.ok === true && type(e.doc) == 'string') ? e.doc : null };",
     "e.ok === true && type(e.doc) == 'string') ? e.doc : readfile(LIVE_DIR + '/events.json') };", "rpc.u_events_no_object"),
    ("sw_reads_falcon", "iop_version: iop_version(PP_ROOT),",
     "iop_version: match(readfile(PP_ROOT + '/lib/falcon.sh') ?? '', /echo \"([^\"]*)\"/)?.[1],", "rpc.software_get"),
    ("popen_in_block", "function inventory_get() {", "function inventory_get() {\n\tconst _p = popen('true');", "rpc.no_process"),
]


def pool_map(fn, items):
    """fn over items in the machine-wide test pool (tools/test_slots.py, next to this tree or under the cwd), results in
    item order; serially without it"""
    for d in (os.path.join(HERE, "..", "..", "..", "tools"), os.path.join(os.getcwd(), "tools")):
        if os.path.isfile(os.path.join(d, "test_slots.py")):
            sys.path.insert(0, os.path.realpath(d))
            import test_slots
            return test_slots.pmap(fn, items, rss_mb=200, label="live_rpc")
    return [fn(x) for x in items]


def rpc(a):
    work = safe_work(a.work)
    ucode = os.path.join(a.root or "", "usr/bin/ucode")
    if not a.root or not os.access(ucode, os.X_OK) or not shutil.which(a.qemu):
        print("live_check: BROKEN PROBE: no target ucode at %s or no %s" % (ucode, a.qemu))
        return 2
    full = open(a.plugin).read()
    if full.count(BLOCK_MARK[0]) != 1 or full.count(BLOCK_MARK[1]) != 1:
        print("live_check: BROKEN PROBE: the LIVE-BEGIN / LIVE-END markers")
        return 2
    acl = open(os.path.join(os.path.dirname(a.plugin), "..", "acl.d", "luci-app-gpon.json")).read()
    aj = json.loads(acl)["luci-app-gpon"]
    check("rpc.acl_read_only", all(m in aj["read"]["ubus"]["luci.gpon"] for m in ("live_get", "inventory_get", "events_get")) and
          not any(m in aj["write"]["ubus"]["luci.gpon"] for m in ("live_get", "inventory_get", "events_get")))
    # W900 (TASKS #657 C3): Under the hood reads events.json / the SLOW document through events_get — no `file` grant on either
    grants = [p for sec in ("read", "write") for p in (aj[sec].get("file") or {})]
    check("rpc.acl_no_live_file_grants", not [p for p in grants if re.search(r"/omci-ng/(events|live_slow_tail|live_slow|live_tail|"
                                                                            r"live_fast|live_now)\.json$", p)],
          [p for p in grants if "omci-ng" in p])
    # TASKS #531 (user, 2026-10-03): the Realtime takeover is gone — Status → Realtime Graphs IS our page (a shipped menu.d file,
    # luci_takeover_check.py's axis); the plugin and its ACL carry no realtime_takeover_* method and no PP_TAKEOVER path any more
    check("rpc.no_takeover_methods", not re.search(r"realtime_takeover|PP_TAKEOVER|realtime-menu\.json", full + acl),
          sorted(set(re.findall(r"realtime_takeover\w*|PP_TAKEOVER|realtime-menu\.json", full + acl))))
    block = block_src_orig(full)
    # TASKS #512: the control and every mutant are independent ucode processes (their own case dirs): the files are written
    # here in order, the processes run in the shared pool (tools/test_slots.py), and everything that prints or judges runs
    # below in the serial order — the output is the serial output. A needle that is not exactly once ends the list there,
    # as the serial loop did (the mutants before it still run and print).
    runs = [("control", block)]
    bad = None
    for name, needle, repl, want in (MUTANTS if a.mutants else []):
        if block.count(needle) != 1:
            bad = (name, block.count(needle))
            break
        runs.append(("m_" + name, block.replace(needle, repl)))
    scripts = [cases_prep(b, full, os.path.join(work, d)) for d, b in runs]
    procs = pool_map(lambda s: cases_exec(a, s), scripts)
    res, wants = cases_result(os.path.join(work, "control"), procs[0])
    base_fails = judge(res, wants, block)
    if not a.mutants:
        return 0
    if base_fails:
        print("live_check: BROKEN PROBE: the unmutated block fails, a mutant cannot be judged")
        return 2
    survived = 0
    for i, (name, needle, repl, want) in enumerate(MUTANTS):
        if bad and name == bad[0]:
            print("live_check: BROKEN PROBE: mutant %s: needle found %d times" % bad)
            return 2
        mb = runs[i + 1][1]
        print("-- mutant %s (must fail %s)" % (name, want))
        mark, pmark = len(FAILS), len(PASSES)
        QUIET[0] = True
        res, wants = cases_result(os.path.join(work, "m_" + name), procs[i + 1])
        f = judge(res, wants, mb)
        QUIET[0] = False
        del FAILS[mark:], PASSES[pmark:]                       # a mutant's failures are expected; only a survivor counts
        caught = want in f
        survived += not caught
        print("%s mutant %s -> %s" % ("ok  " if caught else "SURVIVED", name, "caught" if caught else "NOT caught"))
        if not caught:
            FAILS.append("mutant:" + name)
    print("live_check: %d mutants, %d survived" % (len(MUTANTS), survived))
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("what", choices=("golden", "rpc"))
    ap.add_argument("--unit")
    ap.add_argument("--plugin")
    ap.add_argument("--root")
    ap.add_argument("--qemu", default="qemu-mips-static")
    ap.add_argument("--work", required=True)
    ap.add_argument("--mutants", action="store_true")
    a = ap.parse_args()
    rc = golden(a) if a.what == "golden" else rpc(a)
    if rc:
        return rc
    print("live_check %s: %d passed, %d failed%s" % (a.what, len(PASSES), len(FAILS), (": " + ", ".join(FAILS)) if FAILS else ""))
    if not PASSES:
        print("live_check: BROKEN PROBE: nothing asserted")
        return 2
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
