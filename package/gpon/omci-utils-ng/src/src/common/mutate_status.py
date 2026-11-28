#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mutate_status.py — task #452 step 1: every new behaviour must be load-bearing in a test. TEST ONLY.

    mutate_status.py --top <omci-utils-ng> --work <abs dir ending in /build/scratch/status_mut> --make-vars "<VAR=val ...>"
                     [--only name,name]

For each mutant: a COPY of the tree (src, lib, tools, Makefile and the current build/, so only what the mutant touches
is rebuilt) under <work>/<name>/omci-utils-ng; ONE needle replaced (it must occur exactly once — else BROKEN); the
listed commands run in the copy; the mutant is CAUGHT only if a command fails AND the named assertion is among the
failures. A CONTROL (the unmutated copy, every command the mutants use) must pass first.
rc 0 every mutant caught · 1 a mutant survived · 2 broken probe. The only delete: <work>/<name>, after a realpath check.
#512: the mutants run in parallel through tools/test_slots.py (the machine-wide pool) — each already has its own copy of
the tree, build/ and scratch included, so they share nothing; the lines are printed in MUTANTS order once all have ended,
and a BROKEN mutant stops the report at its place, as before. The control still runs first and alone.
"""
import argparse, os, re, shutil, subprocess, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
import test_slots                # noqa: E402  (#512: the machine-wide case pool)


class Broken(Exception):
    """a BROKEN line: printed in its place, then rc 2"""

# (name, file, needle, replacement, kind, the assertion text that must appear among the failures)
# TASKS #632 step 3 (W830): src/omci_io is gone. The stats page's counting (omio.c's omio_count / ring_put, omio_entry.c's
# attach and send counts) moved into OUR omcid; since W832 it is src/omcid/omcid_sys_hook.c's own (the counters are omcid's
# in-memory struct, src/common/omci_counters.h — no page). The `hookeq` kind (test-omcid-hook-equiv: this tree's hook vs the
# PINNED lib_hook.so, counter by counter) went with the policy stage (TASKS #672, W975): its mutants are in RETIRED with that
# verdict. omcid.json's `omci` counts
# (the monitor's liveness signal, omcid_ubusapi.c) and the P0 verdict (omio_on_recv, in omcid_sys_hook.c) are caught by `hook`
# (hook_test's counts.* / p0.*); the W832 restore rule (omio_counters_add) by `hook` (hook_test's page.restore*).
MUTANTS = [
    # omcid.json `omci` (TASKS #632 step 3): the counts the monitor's stuck check reads
    ("omci_count_dir_swapped", "src/omcid/omcid_ubusapi.c", "\tif (dir == 0u) {                              /* OMIO_DIR_DOWN */",
     "\tif (dir != 0u) {                              /* OMIO_DIR_DOWN */", "hook", "FAIL counts.tx_one_answer"),
    ("omci_every_message_a_request", "src/omcid/omcid_ubusapi.c", "\t\tif (ar == 2u) g_omci.requests++;",
     "\t\tg_omci.requests++;", "hook", "FAIL counts.download_start_and_an_ak"),
    ("omci_send_failed_not_counted", "src/omcid/omcid_hook.c",
     "\t\t\tomcid_api_omci_send_failed();              /* TASKS #632 step 3",
     "\t\t\t(void)0;              /* TASKS #632 step 3", "hook", "FAIL counts.send_refused_is_send_failed"),
    ("omci_failed_send_an_answer", "src/omcid/omcid_hook.c", "\t\telse if (ex.p_data && ex.length >= 4u)\n\t\t\tomcid_api_omci_count(",
     "\t\tif (ex.p_data && ex.length >= 4u)\n\t\t\tomcid_api_omci_count(", "hook", "FAIL counts.send_refused_is_send_failed"),
    ("omci_rx_not_counted", "src/omcid/omcid_hook.c",
     "\tomcid_api_omci_count(OMIO_DIR_DOWN, p + 12, frame_len);", "\t(void)frame_len;", "hook", "FAIL counts.rx_one_request"),
    ("omci_dl_start_lost", "src/omcid/omcid_ubusapi.c", "if ((m[2] & 0x1fu) == 19u) g_omci.dl_start++;",
     "if ((m[2] & 0x1fu) == 18u) g_omci.dl_start++;", "hook", "FAIL counts.download_start_and_an_ak"),
    ("publish_identical", "src/common/omng_status.c", "if (!force && p->valid && p->len == body",
     "if (0 && !force && p->valid && p->len == body", "status_unit", "FAIL publish: identical body -> no write"),
    # W1038 (R4 #4): a document with a secret field is root-only (0600), whatever temp an older writer left
    ("secret_mode_ignored", "src/common/omng_status.c",
     "\tr = omng_status_write_mode(p->path, doc->buf, doc->len, p->mode ? p->mode : OMNG_STATUS_MODE);",
     "\tr = omng_status_write_mode(p->path, doc->buf, doc->len, OMNG_STATUS_MODE);", "status_unit",
     "FAIL publish: a secret document is 0600"),
    ("secret_tmp_mode_kept", "src/common/omng_status.c", "\tif (fchmod(fd, mode)) {", "\tif (0 && fchmod(fd, mode)) {",
     "status_unit", "FAIL publish: a secret document is 0600 (over a 0644 temp)"),
    ("ngd_no_rate_limit", "src/omci_ngd/omci_ngd.c", "\tif (r == 1) pub_next_ms = mono_ms() + NGD_PUB_MIN_MS;",
     "\tif (r == 1) pub_next_ms = 0;", "ngd_json", "FAIL json.rate_limited"),
    ("ngd_sigusr1_ignored", "src/omci_ngd/omci_ngd.c", "\t\t\telse if (sig == SIGUSR1) dump = true;\n", "",
     "ngd_json", "FAIL json.sigusr1_immediate"),
    # (ngd_publishes_identity: RETIRED by W1023 — ngd.json's cfg block is constant; the parse that held the identity is deleted)
    # (W827, 2026-10-19: this one, ring_json_oldest_first and olt_text_unescaped mutate omci_ngd's ngd.json, which the `hub`
    #  kind no longer runs — since TASKS #632 N2.3 the hub's daemon is the PINNED omci_ngd (tools/n2ref.mk), so all three
    #  SURVIVED there. The code is live in THIS tree's omci_ngd (omci_ngd.c: ngd_json_body, ngd_ring_read, ngd_attr_text), so
    #  each is RE-AIMED at a test that runs this tree's daemon or function: integ.py's json scenario (the canary is now ITS
    #  canary, which the document validator's secret scan looks for), ngd_test's ring and OLT-text cases)
    # (TASKS #632 N2.7: ngd.json's `omci` is rendered by ngd_omci_json, the renderer omci_stats.json shares — the section key's line)
    # (W1224 removed ngd.json's `omci`: W1246 re-aims at the close of the `trace` object — the canary still lands in ngd.json)
    ("ngd_json_leaks_loid", "src/omci_ngd/ngd_pure.c", "\tomng_json_bool(sb, in->trace_enabled != 0);\n\tsb_putc(sb, '}');",
     "\tomng_json_bool(sb, in->trace_enabled != 0);\n\tsb_puts(sb, \",\\\"loid\\\":\\\"CANARYLOID77\\\"\");\n\tsb_putc(sb, '}');",
     "ngd_json", "FAIL json.envelope"),
    ("sfp_publishes_password", "src/sfp_i2c/sfp_daemon.c",
     "\t\t\tsb_printf(&sb, \", \\\"auth_mode\\\": %u },\\n\", D.a2id[232]);",
     "\t\t\tsb_puts(&sb, \", \\\"x\\\": \"); json_str(&sb, D.a2id + 160, 72);\n"
     "\t\t\tsb_printf(&sb, \", \\\"auth_mode\\\": %u },\\n\", D.a2id[232]);", "sfp", "!check"),
    # TASKS #632 W832: the restore rule — an omcid's counters continue from the previous omcid's document of this boot
    ("restore_not_summed", "src/omcid/omcid_hook.c", "\tc->other_dev += p->other_dev;\n", "\tc->other_dev = p->other_dev;\n",
     "hook", "FAIL page.restore: every counter summed, created_s the earlier, a stamp the later, the clock word this omcid's"),
    ("restore_ring_overwrites_own", "src/omcid/omcid_hook.c", "\tif (!c->err_head) {", "\tif (1) {",
     "hook", "FAIL page.restore: this omcid's own error ring is kept (it has a record)"),
    ("seed_ignores_restored_past", "src/omcid/omcid_sys_detect.c",
     "pol_det_seed(&D, __atomic_load_n(&pg->dir[OMIO_DIR_DOWN].last_s, __ATOMIC_RELAXED) != 0u, svc, now);",
     "pol_det_seed(&D, false, svc, now);", "hook",
     "FAIL page.seed: the previous omcid's restored counters -> heard (down_seen), no stall yet"),
    ("restore_stamp_summed", "src/omcid/omcid_hook.c",
     "\tc->mib_upload_last_s = later(c->mib_upload_last_s, p->mib_upload_last_s);", "\tc->mib_upload_last_s += p->mib_upload_last_s;",
     "hook", "FAIL page.restore: attaches 1 + 2, the later stamps"),
    # step 2a (W484): the error ring, post_fail, the OLT-G identity, the personal-data stripper (D12)
    ("ring_json_oldest_first", "src/omci_ngd/ngd_pure.c", "u32 n = head - 1u - k, want",
     "u32 n = head - (head < OMIO_ERR_SLOTS ? head : OMIO_ERR_SLOTS) + k, want", "ngd_unit",
     "FAIL ring: newest first, every field"),
    ("ring_torn_slot_accepted", "src/omci_ngd/ngd_pure.c", "if (e->seq != want) continue;", "if (0) continue;",
     "ngd_unit", "FAIL ring: a slot being written is skipped"),
    # (post_fail_not_counted: RETIRED below)
    ("olt_text_unescaped", "src/omci_ngd/ngd_pure.c", "if (c >= 0x20 && c < 0x7f && c != '\\\\') {", "if (1) {",
     "ngd_unit", "FAIL olt text: non-printables and the backslash escaped"),
    ("strip_keeps_personal", "src/common/status_check.py",
     "    if isinstance(spec, str):\n        return (True, v) if _leaf_keeps(spec, keep_cls, own, auth) and _type_ok(spec, v) else (False, None)",
     "    if isinstance(spec, str):\n        return (True, v)", "status_strip", "strip FAIL personal_removed"),
    # TASKS #521: a `secret` field goes in both modes; the leak checks look past it and nowhere else
    ("strip_keeps_secret_with_consent", "src/common/status_check.py",
     "keep_cls = (\"diagnostic\", \"personal\") if keep_personal else (\"diagnostic\",)",
     "keep_cls = (\"diagnostic\", \"personal\", \"secret\") if keep_personal else (\"diagnostic\",)",
     "status_strip", "strip FAIL keep_personal_secret_removed"),
    ("validator_scans_secret_fields", "src/common/status_check.py", "\n    clean = remove_secrets(doc, tool)\n",
     "\n    clean = doc\n", "status_strip", "strip FAIL validator_skips_secret_fields"),
    # TASKS #523 (W746): an `own` value follows its object's class; a "secret": true object's own values are secrets
    ("strip_own_ignores_object", "src/common/status_check.py",
     "    return isinstance(v.get(\"class\"), str) and v[\"class\"] in keep_cls and v.get(\"secret\", False) is False",
     "    return True", "status_strip", "strip FAIL own_personal_removed"),
    ("strip_own_secret_kept", "src/common/status_check.py", "and v.get(\"secret\", False) is False", "and True",
     "status_strip", "strip FAIL own_secret_removed_both"),
    # (W1354 re-aimed: D40 made the vendor id a diagnostic maker code, and W1353 removed the model document — the equipment id
    # omcid presents, omcid.json identity.equipment_id, is the identity value that stays personal)
    ("d12_omcid_identity_made_diagnostic", "src/common/status_schema_v1.json",
     "\"ont_version\": \"str?|personal\", \"equipment_id\": \"str?|personal\",",
     "\"ont_version\": \"str?|personal\", \"equipment_id\": \"str?|diagnostic\",", "status_strip",
     "d12 pin FAIL omcid.identity.equipment_id"),
    # D12 "Keep structure" (2026-10-01): a structural field reclassified diagnostic stays kept, an identity field stays stripped
    # (W978 re-anchored: the Service Map's tconts[] carry an alloc_id too since W979 — the needle is qos_hw's row)
    ("d12_structure_back_to_personal", "src/common/status_schema_v1.json",
     "\"idx\": \"int|diagnostic\", \"alloc_id\": \"int|diagnostic\"",
     "\"idx\": \"int|diagnostic\", \"alloc_id\": \"int|personal\"", "status_strip", "d12 pin FAIL qos_hw.tconts[].alloc_id"),
    # (W827 re-anchored: the GPON serial is `secret` since D38 / W815 — a credential; status_check's pin says so too)
    ("d12_identity_made_diagnostic", "src/common/status_schema_v1.json", "\"gpon_sn\": \"str?|secret\"",
     "\"gpon_sn\": \"str?|diagnostic\"", "status_strip", "d12 pin FAIL sfp_i2c.identity.gpon_sn"),
    ("validator_blind_past_secrets", "src/common/status_check.py",
     "        return None if c == \"secret\" or (c == \"own\" and sec) else v", "        return None",
     "status_strip", "strip FAIL validator_sees_a_secret_elsewhere"),
    # r626 (W713 P5): the JSON building blocks' fast paths stay byte-identical to the pre-r626 definitions (differentials)
    ("sb_short_copy_wrong", "lib/str/str.c", "\tcase 3: d[2] = q[2]; __attribute__((fallthrough));",
     "\tcase 3: d[2] = q[1]; __attribute__((fallthrough));", "lib_unit", "sb fast paths == the pre-r626 definitions"),
    # (MIPS: on the host, ASan stops the run at the first one-byte overrun, before the differential names it)
    ("sb_putc_bound_off", "lib/str/str.c", "\tif (sb->len + 1u >= sb->cap) {", "\tif (sb->len + 1u > sb->cap) {",
     "lib_unit_mips", "sb fast paths == the pre-r626 definitions"),
    ("sb_putu64_fast_path_wrong", "lib/str/str.c", "\t\tsb_putu(sb, (u32)v);\n", "\t\tsb_putu(sb, (u32)v + 1u);\n",
     "lib_unit", "sb fast paths == the pre-r626 definitions"),
    ("json_run_short", "src/common/omng_status.c", "\t\t\t\tsb_putn(sb, s + i, j - i);",
     "\t\t\t\tsb_putn(sb, s + i, j - i - (j - i > 3u));", "status_unit",
     "FAIL json string: the plain-run copy == the byte-by-byte definition (overflow included)"),
    ("json_run_cut_differs", "src/common/omng_status.c", "\t\t\tfor (; i < j; i++) sb_putc(sb, s[i]);",
     "\t\t\tsb->overflow = true;\n\t\t\ti = j;", "status_unit",
     "FAIL json string: the plain-run copy == the byte-by-byte definition (overflow included)"),
]

# mutants retired, each with its verdict (never dropped silently)
RETIRED = {
    'count_dir_swapped': 'TASKS #672 (W975): test-omcid-hook-equiv (hub_inproc vs the pinned lib_hook.so) is deleted with the policy stage; the counting in omcid_hook.c is held by test-omcid-hook (hook_test counts.* / page.*) and api_xdiff `counters` — re-aim this mutant there when a check names this counter',
    'slot_171_lost': 'TASKS #672 (W975): test-omcid-hook-equiv (hub_inproc vs the pinned lib_hook.so) is deleted with the policy stage; the counting in omcid_hook.c is held by test-omcid-hook (hook_test counts.* / page.*) and api_xdiff `counters` — re-aim this mutant there when a check names this counter',
    'err_column_dropped': 'TASKS #672 (W975): test-omcid-hook-equiv (hub_inproc vs the pinned lib_hook.so) is deleted with the policy stage; the counting in omcid_hook.c is held by test-omcid-hook (hook_test counts.* / page.*) and api_xdiff `counters` — re-aim this mutant there when a check names this counter',
    'extended_result_at_8': 'TASKS #672 (W975): test-omcid-hook-equiv (hub_inproc vs the pinned lib_hook.so) is deleted with the policy stage; the counting in omcid_hook.c is held by test-omcid-hook (hook_test counts.* / page.*) and api_xdiff `counters` — re-aim this mutant there when a check names this counter',
    'no_attach_count': 'TASKS #672 (W975): test-omcid-hook-equiv (hub_inproc vs the pinned lib_hook.so) is deleted with the policy stage; the counting in omcid_hook.c is held by test-omcid-hook (hook_test counts.* / page.*) and api_xdiff `counters` — re-aim this mutant there when a check names this counter',
    'send_fail_not_counted': 'TASKS #672 (W975): test-omcid-hook-equiv (hub_inproc vs the pinned lib_hook.so) is deleted with the policy stage; the counting in omcid_hook.c is held by test-omcid-hook (hook_test counts.* / page.*) and api_xdiff `counters` — re-aim this mutant there when a check names this counter',
    'ring_not_written': 'TASKS #672 (W975): test-omcid-hook-equiv (hub_inproc vs the pinned lib_hook.so) is deleted with the policy stage; the counting in omcid_hook.c is held by test-omcid-hook (hook_test counts.* / page.*) and api_xdiff `counters` — re-aim this mutant there when a check names this counter',
    'olt_attr_not_posted': 'TASKS #672 (W975): the mutated code is gone (src/omcid/omcid_hook.c: the needle occurs 0 times)',
    "olt_decode_into_trailer": "TASKS #658 F3 (W907): ngd_olt_decode is deleted — the replay and pol_xdiff decode the OLT-G Set with "
                               "OUR omcid's pol_olt_note; its twin is mutate_rules.py n658_olt_decode_into_trailer (polentry)",
    "post_fail_not_counted": "TASKS #632 step 3 (W830): its code is gone — the datagram post (omio_entry.c's post_event, the only "
                             "writer of post_fail) went with the datagrams at N2.3 and src/omci_io at step 3; OUR omcid posts none, "
                             "and hub_equiv's no_datagram asserts OUR counters' post_fail is 0 after every run (W832; the page's own "
                             "post_fail standing still until then)",
}

KINDS = {
    "hook": ["make test-omcid-hook"],
    "status_unit": ["make test-common-status"],
    "lib_unit": ["make test-host"],
    "lib_unit_mips": ["make test-mips"],
    "status_strip": ["python3 src/common/status_check.py --selftest-synthetic"],
    "ngd_unit": ["make test-omci_ngd-unit"],
    "ngd_json": ["make build/mips/omci_ngd.sbx",
                 "bash src/omci_ngd/sandbox/run.sh $COPY/build/scratch/omci_ngd "
                 "$COPY/build/mips/omci_ngd.sbx $COPY/src/omci_ngd json"],
    "sfp": ["make build/mips/sfp_i2c.sbx",
            "python3 src/sfp_i2c/test/sbx_diff.py --ours $COPY/build/mips/sfp_i2c.sbx --work $COPY/build/scratch/sfp_i2c_sandbox "
            "--sandbox $SFP_SANDBOX --only dm_status_loid"],
}


def sh(cmd, cwd, env, timeout=1200):
    p = subprocess.run(cmd, shell=True, cwd=cwd, env=env, capture_output=True, timeout=timeout)
    return p.returncode, (p.stdout + p.stderr).decode(errors="replace")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--top", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--make-vars", default="")
    ap.add_argument("--sfp-sandbox", required=True)
    ap.add_argument("--only", default="")
    a = ap.parse_args()
    top = os.path.realpath(a.top)
    work = os.path.realpath(a.work)
    if not work.endswith("/build/scratch/status_mut") or ".." in a.work:
        print("mutate_status: BROKEN: --work must end in /build/scratch/status_mut"); return 2
    os.makedirs(work, exist_ok=True)
    muts = [m for m in MUTANTS if not a.only or m[0] in a.only.split(",")]

    def copy(name, mut):
        d = os.path.join(work, name)
        if os.path.lexists(d):
            if os.path.islink(d) or not os.path.realpath(d).startswith(work + "/"):
                raise Broken("mutate_status: BROKEN: refusing to remove %s" % d)
            shutil.rmtree(d)
        c = os.path.join(d, "omci-utils-ng")
        os.makedirs(c)
        for sub in ("src", "lib", "tools", "tests"):
            shutil.copytree(os.path.join(top, sub), os.path.join(c, sub), symlinks=True,
                            ignore=shutil.ignore_patterns("__pycache__"))
        shutil.copy2(os.path.join(top, "Makefile"), c)
        # the current build (mtimes kept): make rebuilds only what the mutated file feeds; no scratch, no sandboxes
        shutil.copytree(os.path.join(top, "build"), os.path.join(c, "build"), symlinks=True,
                        ignore=shutil.ignore_patterns("scratch"))
        if mut:
            p = os.path.join(c, mut[1])
            t = open(p).read()
            if t.count(mut[2]) != 1:
                raise Broken("mutate_status: BROKEN: needle of %s found %d times in %s" % (name, t.count(mut[2]), mut[1]))
            open(p, "w").write(t.replace(mut[2], mut[3]))
            os.utime(p)
        return c

    def run(c, kind):
        env = dict(os.environ, COPY=c, SFP_SANDBOX=a.sfp_sandbox, MAKEFLAGS="")
        out = ""
        for cmd in KINDS[kind]:
            if cmd.startswith("make "):
                cmd = cmd + " " + a.make_vars
            rc, o = sh(cmd, c, env)
            out += o
            if rc:                                            # sbx_diff: rc 1 on an UNEXPECTED row
                return rc, out
        return 0, out

    kinds = sorted({m[4] for m in muts})
    try:
        c = copy("control", None)
    except Broken as e:
        print(e); return 2
    for k in kinds:
        rc, out = run(c, k)
        if rc:
            print("mutate_status: BROKEN: the CONTROL fails %s (rc %d)\n%s" % (k, rc, out[-2500:])); return 2
    print("mutate_status: control passes (%s)" % ", ".join(kinds))
    def mutant(m):
        """-> ("broken" | "caught" | "survived", the line); nothing is printed here (the report keeps MUTANTS order)"""
        try:
            c = copy(m[0], m)
        except Broken as e:
            return "broken", str(e)
        rc, out = run(c, m[4])
        caught = rc != 0 and m[5] in out
        if rc != 0 and not caught and ("error:" in out or "BROKEN" in out):
            return "broken", "mutate_status: BROKEN: %s failed to build or probe\n%s" % (m[0], out[-2000:])
        if caught:
            shutil.rmtree(os.path.join(work, m[0]))
        return ("caught" if caught else "survived"), \
            "mutate_status: %-28s %-8s %s" % (m[0], "caught" if caught else "SURVIVED", m[5])

    survived = 0
    for status, line in test_slots.pmap(mutant, muts, rss_mb=800, label="status_mut"):
        print(line)
        if status == "broken":
            return 2
        survived += status == "survived"
    print("mutate_status: %d mutants, %d caught, %d survived (%d retired: %s)" % (len(muts), len(muts) - survived, survived,
                                                                                  len(RETIRED), ", ".join(sorted(RETIRED))))
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
