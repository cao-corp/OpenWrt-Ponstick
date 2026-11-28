#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mutate.py — every behaviour omci_ngd claims must be load-bearing in a test: remove it, and a NAMED assertion fails.

    mutate.py --src <src/omci_ngd> --work <dir> --mips-cc "<cc + flags>" --mips-lib <librt.a> --host-cc "<cc + flags>"
              --host-lib "<rt pure .c files>" --stock2 <gpon> --top <omci-utils-ng> [--gpon-pkg <openwrt package/gpon>]

For each mutant: copy src/omci_ngd to <work>/<name>/src, replace ONE needle (it must occur exactly once — else BROKEN),
build, run the scenarios / unit tests named below, and require rc 1 with EVERY listed assertion among the failures.
A CONTROL (the unmutated copy, same commands) must pass first, or the harness itself is broken.
rc 0 every mutant caught · 1 a mutant survived · 2 broken probe · 75 none survived, but a control or a mutant's named row was
left unmeasured by a starved host (live_sbx's "BRKN" rows, tools/host_starve.py; W837).
The control's runs and the mutants run in tools/test_slots.py's machine-wide pool (TASKS #512), the longest first (EST);
the output is printed afterwards in the serial order.
"""
import argparse, os, re, shutil, subprocess, sys, time

# (name, file, needle, replacement, kind, scenarios, assertions that must FAIL)
MUTANTS = [
    # W895 (TASKS #657 C1 + C3): the object omci_ngd. kind "events" = sandbox/events_sbx.py ev_api (status / events / publish,
    # the material-change events), "live" = sandbox/live_sbx.py lv_api (live / inventory), "ngdunit" / "liveunit" = the host
    # unit tests (ngd_api.c, the window)
    # W1038 (R4 #4): events.json and live_inv.json carry class-secret fields: root-only
    ("events_doc_world_readable", "omci_ngd.c", ".path = P_events, .mode = OMNG_STATUS_MODE_SECRET };", ".path = P_events };",
     "events", "ev_basic", ["events.secret_docs_root_only"]),
    ("live_inv_world_readable", "ngd_live_sys.c", "render_inv, NULL, OMNG_STATUS_MODE_SECRET) == 0) {",
     "render_inv, NULL, OMNG_STATUS_MODE) == 0) {", "events", "ev_basic", ["events.secret_docs_root_only"]),
    ("api_stale_seq_unchanged", "omci_ngd.c", "\tif (c->have_seq && c->seq == d->seq) {", "\tif (c->have_seq) {",
     "events", "ev_api", ["events.api_stale_seq_gets_doc"]),
    ("api_doc_other_state", "omci_ngd.c", "return api_doc(&srv_ev, ev_doc, &ev_pub, c, rb);",
     "return api_doc(&srv_ev, json_doc, &ev_pub, c, rb);", "events", "ev_api", ["events.api_events_identity"]),
    ("api_srv_not_updated", "omci_ngd.c", "\tsrv_update(&srv_ngd, &sb, &pub, r);                 /* W895 */\n", "",
     "events", "ev_api", ["events.api_stale_seq_gets_doc", "events.api_status_identity_after_change"]),
    ("api_seq_not_the_text", "ngd_api.c", "\tfor (u32 i = 0; i < bn; i++) h = (h ^ (u8)b[i]) * 0x100000001b3ull;\n", "",
     "events", "ev_api", ["events.api_status_seq_is_the_text"]),
    ("api_event_dropped", "ngd_api.c", "\t\temit(a, s, m, best, (*mark_of(a, best))++, 0);",
     "\t\tif (best != R_AL) emit(a, s, m, best, (*mark_of(a, best))++, 0);\n\t\telse (*mark_of(a, best))++;",
     "events", "ev_api", ["events.api_events_vs_alarms"]),
    ("api_no_announce", "omci_ngd.c", "\t\tngd_api_announce(&ann, &evm, ngd_live_inv_seq(), &ev_sink);\n\t\twake_phase(\"live\");",
     "\t\twake_phase(\"live\");", "events", "ev_api", ["events.api_events_vs_timeline"]),
    ("api_ev_not_numbered", "ngd_api.c", "\trb->u32(rb->u, \"ev\", ++a->ev);", "\trb->u32(rb->u, \"ev\", a->ev);",
     "ngdunit", None, ["api: every new ring entry once, in time order across the rings; interval_end not evented"]),
    ("api_lost_not_skipped", "ngd_api.c", "\t\t\ta->ev += gone;\n", "", "ngdunit", None,
     ["api: 8 overwritten: ev 7..14 skipped, 15..46 sent"]),
    ("api_publish_not_flushing", "omci_ngd.c", "\t\tdocs_flush();\n\t\tngd_ub_counts(&k);", "\t\tngd_ub_counts(&k);",
     "events", "ev_api", ["events.api_publish_writes_now"]),
    ("api_type_id_kept", "ngd_ubus.c", "\tg_type.id = 0;\n", "", "events", "ev_api", ["events.api_object_after_ubusd_restart"]),
    ("api_live_no_heartbeat", "ngd_live_sys.c", "\tif (c->watch)                                     /* R3:",
     "\tif (0)                                     /* R3:", "live", "lv_api", ["live.api_call_starts_fast"]),
    # W900: `watch: false` is a read (the assistant's, Under the hood's, the harness's own reads), never a heartbeat
    ("api_live_watch_ignored", "ngd_live_sys.c", "\tif (c->watch)                                     /* R3:",
     "\tif (1)                                     /* R3:", "live", "lv_api", ["live.api_watch_false_not_a_heartbeat"]),
    ("api_live_watch_not_parsed", "ngd_ubus.c", "\t\tif (tb[A4] && !bool_of(tb[A4], &c->watch))",
     "\t\tif (0 && tb[A4] && !bool_of(tb[A4], &c->watch))", "live", "lv_api", ["live.api_watch_false_not_a_heartbeat"]),
    ("api_live_other_window", "ngd_live_sys.c", "\t*more = ngd_live_window(R, have_since, since, page, &b.last, &b.skip);",
     "\t*more = ngd_live_window(R, have_since, since, page, &b.last, &b.skip);\n\tb.skip += b.skip == 0 && R->n > 1u;",
     "live", "lv_api", ["live.api_live_identity"]),
    ("api_cut_keeps_newest", "ngd_live_sys.c", "\t\tb.skip += b.last - b.last / 2u;", "\t\t(void)0;",
     "live", "lv_api", ["live.api_page_cut_to_fit"]),
    ("api_inv_not_the_text", "ngd_live_sys.c", "rb->text_put(u, inv_doc, inv_doc_len) < 0) {",
     "rb->text_put(u, inv_doc, inv_doc_len - 2u) < 0) {", "live", "lv_api", ["live.api_inventory_identity"]),
    ("api_window_newest_first", "ngd_live.c", "\telse first = since + 1u < oldest ? oldest : since + 1u;",
     "\telse first = oldest + 0u * since + (R->seq - oldest + 1u > page ? R->seq - oldest + 1u - page : 0u);", "liveunit", None,
     ["live: w895: since 0: the OLDEST 64 held (6..69), more"]),
    # 2026-10-21: json.ubus_counted had no mutant; it now waits (bounded) for the counts, so prove a daemon that never counts
    # the mib.reset event still fails it
    ("ubus_mib_reset_not_counted", "ngd_ubus.c", "\tC.events[e.kind]++;",
     "\tif (e.kind != NGD_UB_MIB_RESET) C.events[e.kind]++;", "sbx", "json", ["json.ubus_counted"]),
    ("read_only_4095", "ngd_pure.c", "\tclen = strnlen(content, len);", "\tclen = strnlen(content, len < 4095 ? len : 4095);",
     "ngdunit", None, ["trace: omci_record past byte 4095 is read"]),
    ("init_prepare_after_instance", "files/omci_ngd.init", '\t"$PROG" --prepare\n\tprocd_open_instance\n',
     '\tprocd_open_instance\n\t"$PROG" --prepare\n', "init", None, ["FAIL init.prepare_then_instance"]),
    # W1038 (R4 #1): the synchronous stop — a K link before config_onu's / the logger's, a term_timeout, the wait for the exit
    ("init_no_stop_link", "files/omci_ngd.init", "\nSTOP=05\n", "\n", "init", None, ["FAIL init.stop_link"]),
    ("init_stop_after_config_onu", "files/omci_ngd.init", "\nSTOP=05\n", "\nSTOP=20\n", "init", None, ["FAIL init.stop_before"]),
    ("init_stop_not_waited", "files/omci_ngd.init", '\ttimeout "$STOP_WAIT_S" flock "$LOCK" true && return 0\n',
     "\treturn 0\n", "init", None, ["FAIL init.stop_waits_for_exit", "FAIL init.stop_bounded"]),
    ("init_stop_unbounded", "files/omci_ngd.init", '\ttimeout "$STOP_WAIT_S" flock "$LOCK" true && return 0\n',
     '\tflock "$LOCK" true && return 0\n', "init", None, ["FAIL init.stop_bounded"]),
    ("init_no_term_timeout", "files/omci_ngd.init", "\tprocd_set_param term_timeout 12\n", "", "init", None,
     ["FAIL init.stop_bounds"]),
    ("state_not_restored", "omci_ngd.c", "\tif (n > 0) ngd_state_parse(&st, b, (size_t)n);", "\t(void)n;", "sbx", "restart",
     ["restart.state_kept"]),
    # (W1023: flag_prefix_1 — Wake's strcmp(buf, "1") flag — went with the cfg parse; the one below is judged by the unit
    #  tests since the Wake differential went with it; W1099: atoi_host_semantics went with ngd_atoi_u16, whose only caller
    #  was the rules environment's class list)
    ("no_escape_decode", "ngd_pure.c", "if (p[i] == '\\\\' && i + 1 < vlen && p[i + 1] == '0')", "if (0)",
     "ngdunit", None, ["uci_val first occurrence, \\0 escape, limit"]),
    # step 2d (W486): driver events. kind "unit" = test/ngd_ev_test.c on the host (ASan/UBSan), "events" =
    # sandbox/events_sbx.py against the fake driver
    # TASKS #521: a credential is KEPT, marked secret, and lives only in the credential object
    ("ev_credential_not_marked", "ngd_ev.c", "bool cred = dir == NGD_DIR_US && (id == 2u || id == 5u);", "bool cred = false;",
     "unit", None, ["ev: Password / Encryption_Key entries kept, marked secret (the latest key fragment)", "ev: Password json: the password kept, marked secret"]),
    ("ev_credential_in_info", "ngd_ev.c", "\t\tmemcpy(n.cred, c, 10);\n", "\t\tmemcpy(n.cred, c, 10);\n\t\tmemcpy(n.info, c, 10);\n",
     "unit", None, ["ev: no credential byte OUTSIDE the credential objects"]),
    ("live_cmdline_credentials_lost", "ngd_live.c", "\t\t\tif (sec) put_token(&ss, in + b, i - b);\n", "\t\t\tif (0) put_token(&ss, in + b, i - b);\n",
     "liveunit", None, ["live: cmdline_credentials holds exactly the replaced tokens, as they are (TASKS #521)"]),
    ("ev_neighbour_serial_kept", "ngd_ev.c", "\t\tif (!own) {\n\t\t\texplicit_bzero(n.ident, sizeof n.ident);",
     "\t\tif (0) {\n\t\t\texplicit_bzero(n.ident, sizeof n.ident);", "unit", None,
     ["ev: another ONU's serial is not kept"]),
    ("ev_no_wipe", "ngd_ev.c", "\t\texplicit_bzero(el + 8, len - 8u);", "\t\t(void)0;",
     "unit", None, ["ev: credential bytes wiped from the element"]),
    ("ev_ring_oldest_first", "ngd_ev.c", "(idx = ((m)->n - 1u - k) % (N))", "(idx = (k) % (N))",
     "unit", None, ["ev: timeline newest first"]),
    ("ev_link_speed_duplex_swapped", "ngd_ev.c", "e->speed = get_be32(p + 12); e->duplex = get_be32(p + 16);",
     "e->speed = get_be32(p + 16); e->duplex = get_be32(p + 12);", "unit", None, ["ev: link speed/duplex from words 3/4"]),
    ("ev_mask_small_fifo", "ngd_ev.h", "(1u << NGD_ONU_EV_EXCEPTION) | (1u << NGD_ONU_EV_BRIDGE_TCA) |",
     "(1u << NGD_ONU_EV_BRIDGE_TCA) |", "unit", None, ["ev: the mask selects the 4 KiB FIFO"]),
    ("ev_servo_dirties", "ngd_ev.c", "\t\tif (m->servo_active) return false;     /* ~18 a second", "\t\t/* ~18 a second",
     "events", "ev_throttle", ["events.servo_no_rewrite"]),
    ("ev_no_overflow_episode", "ngd_ev.c", "\t\tif (!d->last_overflow) d->overflows++;\n", "",
     "events", "ev_ovf_cap", ["events.ovf_trip_suspends"]),
    # W1288 (TASKS #702): the windows a device was not read (events.json gaps[], the agent's lost[] rows)
    ("gap_overflow_unsaid", "omci_ngd.c",
     "\t\t\tngd_ev_gap_open(&evm, NGD_DEV_ONU, NGD_GAP_OVERFLOW, onu_drain_ms ? onu_drain_ms : s->since_ms);\n", "",
     "events", "ev_ovf_cap", ["events.ovf_gap_open"]),
    ("gap_overflow_never_ends", "omci_ngd.c",
     "\tngd_ev_gap_close(&evm, NGD_DEV_ONU, now);       /* W1288: the overflow's window ends with the pause */\n", "",
     "events", "ev_ovf_cap", ["events.ovf_gap_closed_at_resume"]),
    ("gap_blocked_at_start_unsaid", "omci_ngd.c",
     "\tif (evm.ovf_blocked) ngd_ev_gap_open(&evm, NGD_DEV_ONU, NGD_GAP_OVERFLOW, mono_ms());\n", "",
     "events", "ev_ovf_cap", ["events.ovf_cap_gap_after_restart"]),
    ("gap_unsubscribed_unsaid", "omci_ngd.c",
     "\tif (was) ngd_ev_gap_open(&evm, (u32)d, NGD_GAP_UNSUBSCRIBED, mono_ms());", "\t(void)was;",
     "events", "ev_gone", ["events.gone_gap_open"]),
    ("gap_not_closed_at_subscribe", "omci_ngd.c",
     "\t\tngd_ev_gap_close(&evm, (u32)d, now);       /* W1288: an unsubscribed (or given-up) window ends here */\n", "",
     "events", "ev_gone", ["events.gone_gap_closed_at_resubscribe"]),
    ("gap_stall_unsaid", "omci_ngd.c",
     "\t\tif (dev_fd[d] >= 0) ngd_ev_gap_add(&evm, (u32)d, NGD_GAP_STALL, now > gone ? now - gone : 0, now);", "\t\t(void)d;",
     "events", "ev_stall", ["events.stall_gap_both_devices"]),
    ("gap_second_open_window", "ngd_ev.c", "\tif (!gap_open_of(m, dev)) gap_push(m, dev, cause, from_ms, 0, true);",
     "\tgap_push(m, dev, cause, from_ms, 0, true);", "unit", None,
     ["gaps: a failure or a stall inside an open window is part of it (no second entry)"]),
    ("ev_optic_not_throttled", "ngd.h", "#define NGD_EV_OPTIC_MIN_MS 500u", "#define NGD_EV_OPTIC_MIN_MS 0u",
     "events", "ev_throttle", ["events.optic_drains_bounded"]),
    # the overflow guard (W490 X1): each part must be load-bearing in a stall / burst / lifecycle / cap scenario
    ("guard_no_suspend", "ngd_guard.c", "\t\tif (dev_fd[d] >= 0) ngd_drv_suspend(d, dev_fd[d]);\n", "",
     "events", "ev_stall", ["events.stall_no_overflow_lines"]),
    # W892: the daemon blocked in a system call (alive, not stopped) — the separate guardian must cover it as a SIGSTOP
    ("guard_no_suspend_blocked", "ngd_guard.c", "\t\tif (dev_fd[d] >= 0) ngd_drv_suspend(d, dev_fd[d]);\n", "",
     "events", "ev_blocked", ["events.blocked_no_overflow_lines"]),
    # W892: a guardian that exits before it set up is a failed start (handles given up), not restarted at every wake-up
    ("guard_exit_restarted", "omci_ngd.c", "\t\t\tif (WIFEXITED(status) && guard && !__atomic_load_n(&guard->ready, __ATOMIC_ACQUIRE)) {",
     "\t\t\tif (0) {", "events", "ev_guard_fail", ["events.guard_exit_before_ready_gives_up"]),
    ("guard_no_grace", "ngd_guard.c",
     "if (r > 0 && (p.revents & POLLIN) && __atomic_load_n(&guard->drained, __ATOMIC_ACQUIRE) == d0)",
     "if (r > 0 && (p.revents & POLLIN) && __atomic_load_n(&guard->drained, __ATOMIC_ACQUIRE) == d0 && 0)",
     "events", "ev_burst", ["events.burst_no_overflow_lines"]),
    # W1144 (TASKS #724): the grace rule's baseline is the daemon's drain count taken BEFORE the poll. Taken after the poll (the
    # pre-W1144 order, with the heartbeat) it can already count the drain of the data the poll saw: a daemon reading every
    # element 50 ms after it arrives is suspended when the next one lands just before the check
    ("guard_baseline_after_poll", "ngd_guard.c", "\t\tmono_sleep_ms(NGD_EV_GRACE_MS);\n\t\tp.revents = 0;",
     "\t\td0 = __atomic_load_n(&guard->drained, __ATOMIC_ACQUIRE);\n\t\tmono_sleep_ms(NGD_EV_GRACE_MS);\n\t\tp.revents = 0;",
     "events", "ev_guard_race", ["events.guard_race_no_suspension"]),
    # ... and the count must move after every ONU drain (the daemon's half): without it a daemon that reads is suspended
    ("guard_drain_not_counted", "omci_ngd.c", "\telse if (guard)                               /* W1144: after the reads",
     "\telse if (0)                                   /* W1144: after the reads", "events", "ev_guard_race",
     ["events.guard_race_no_suspension"]),
    ("down_keeps_guardian", "omci_ngd.c", "\t\tguard_kill();                   /* \u26d4 first:",
     "\t\t(void)0;                        /* \u26d4 first:", "events", "ev_guard_life", ["events.down_releases_handle"]),
    ("guard_no_pdeathsig", "ngd_guard.c", "\tprctl(1 /* PR_SET_PDEATHSIG */, SIGKILL, 0, 0, 0);\n", "",
     "events", "ev_guard_life", ["events.no_handle_left"]),
    ("no_overflow_trip", "omci_ngd.c", "\t\t\tovf_trip(now);\n", "\t\t\t(void)ovf_trip;\n",
     "events", "ev_ovf_cap", ["events.ovf_trip_suspends"]),
    ("ovf_count_not_kept", "omci_ngd.c", "\tio_replace_file(P_ovf, b, strlen(b), 0644);\n", "",
     "events", "ev_ovf_cap", ["events.ovf_cap_survives_restart"]),
    ("ev_no_retry", "omci_ngd.c", "\t\tif ((dev_fd[0] < 0 || dev_fd[1] < 0) && now >= sub_next_ms) subscribe(now);\n", "",
     "events", "ev_missing", ["events.late_device_subscribed"]),
    ("ev_enable_rc_ignored", "omci_ngd.c", "\t\tif (r) { dev_down(d, r, \"enable\"); continue; }\n", "",
     "events", "ev_enable_fail", ["events.enable_fail_not_subscribed"]),
    ("ev_log_every_retry", "omci_ngd.c", "\tif (!dev_logged[d] || was) {", "\tif (!dev_logged[d] || was || 1) {",
     "events", "ev_missing", ["events.missing_one_log_line"]),
    # TASKS #498 phase 1: the live sampler. kind "live" = sandbox/live_sbx.py (fake /proc + fake driver), "liveunit" =
    # test/ngd_live_test.c on the host, "livegold" = test/live_check.py golden (the registry against the golden schema)
    ("live_want_ignored", "ngd_live.c", "\tbool want = L->want_ms && now_ms - L->want_ms < NGD_LIVE_WANT_MS;",
     "\tbool want = 0 && L->want_ms && now_ms - L->want_ms < NGD_LIVE_WANT_MS;", "live", "lv_basic", ["live.fast_starts"]),
    ("live_start_late", "ngd_live.c", "\t\tL->fast_due = now_ms;                 /* the first FAST sample at once */",
     "\t\tL->fast_due = now_ms + 3000u;", "live", "lv_basic", ["live.fast_starts"]),
    ("live_no_stop", "ngd_live.c", "\tif (!want && L->fast_on) {", "\tif (0 && !want && L->fast_on) {",
     "live", "lv_basic", ["live.fast_stops"]),
    ("live_slow_only_fast", "ngd_live_sys.c", "\tif (now >= L.slow_due) {\n\t\tsample_slow",
     "\tif (L.fast_on && now >= L.slow_due) {\n\t\tsample_slow", "live", "lv_basic", ["live.slow_while_idle"]),
    # W837: the same defect WITHOUT the busy loop live_slow_only_fast makes (its slow_due stays in the past, so the loop spins and,
    # beside a loaded host, sits on the run queue — slow_while_idle then cannot tell it from starvation and says BROKEN): the
    # idle tick is skipped and re-armed, so the daemon sleeps like a healthy one and the row FAILS at any load
    ("live_slow_skipped_idle", "ngd_live_sys.c", "\tif (now >= L.slow_due) {\n\t\tsample_slow(now);\n\t\tdid = true;\n\t}",
     "\tif (now >= L.slow_due) {\n\t\tif (L.fast_on) sample_slow(now); else L.slow_due = now + NGD_LIVE_SLOW_MS;\n\t\tdid = true;\n\t}",
     "live", "lv_basic", ["live.slow_while_idle"]),
    # W900 (TASKS #657 C1): the readers' files are retired — never written again
    ("live_retired_written", "ngd_live_sys.c", "\twrite_file(P_now, render_doc, &b, OMNG_STATUS_MODE);\n}",
     "\twrite_file(P_now, render_doc, &b, OMNG_STATUS_MODE);\n\twrite_file(ROOT NGD_DIR \"/live_tail.json\", render_doc, &b, "
     "OMNG_STATUS_MODE);\n}", "live", "lv_basic", ["live.retired_files_absent"]),
    ("live_now_two", "ngd_live_sys.c", "struct body_arg b = { NGD_LIVE_RING_FAST, 1, L.fast_on,",
     "struct body_arg b = { NGD_LIVE_RING_FAST, 2, L.fast_on,", "live", "lv_basic", ["live.now_is_the_newest"]),
    ("live_inv_always", "ngd_live_sys.c", "\tif (inv_valid && crc == inv_crc && sb.len == inv_len) return false;\n", "",
     "live", "lv_basic", ["live.inv_not_rewritten"]),
    # (r626 P7: live_no_restore became live2_not_attached below; the version-1 reader only converts a pre-r626 file now, so its
    # "this boot" check is held by the unit test)
    ("live_cli_not_read", "ngd_live_sys.c",
     "\t\t\tif (!w->cli || !(rep = cli_get(&sc, w->cli))) break;",
     "\t\t\tif (!w->cli || !(rep = cli_get(&sc, w->cli)) || w->cli == &sbx_cli) break;",
     "live", "lv_cli", ["live.cli_parsed"]),
    # TASKS #498 phase 1b (W900: the SLOW JSONs are retired — the `live` method renders the ring at the call, so the two
    # mutants of their write rule, live_slow_json_always and live_slow_tail_only_fast, went with them)
    ("live_mid_every_tick", "ngd_live_sys.c", "\tif (L.fast_k++ % NGD_LIVE_MID_EVERY == 0) mask |= 1u << NGD_LIVE_PER_MID;",
     "\tL.fast_k++;\n\tmask |= 1u << NGD_LIVE_PER_MID;", "live", "lv_basic", ["live.mid_every_5"]),
    ("live_carry_off", "ngd_live.c",
     "\t\t\tif (w->per != NGD_LIVE_PER_FAST && L->carry_have[r]) out[r] = L->carry[r];   /* MID / SLOW: its last */\n", "",
     "liveunit", None, ["live: a MID rate over its own 5 s, a SLOW row carried"]),
    ("live_never_gate_off", "ngd_live.c", "\t\tif (str_eq(verb, never_verbs[i])) return true;", "\t\t(void)verb;",
     "liveunit", None, ["live: gate: every never-list verb is recognised as forbidden"]),
    ("live_registry_forbidden_verb", "ngd_live.c", '"gtcrg", { 0, 0, 0, 0 }, "ranged_delay" };', '"gtcag", { 0, 0, 0, 0 }, "ranged_delay" };',
     "liveunit", None, ["live: gate: every command of the sampler is allowed, builds, and has no reset mask"]),
    ("live_tx_nw_while_off", "ngd_live.c", "\t\tif (en != 1u) return false;\n", "",
     "liveunit", None, ["live: TX power null while tx_enable = 0"]),
    ("live_wrap_is_reset", "ngd_live.c", "\t\tif (m < 0x80000000u) { *d = m; return 1; }       /* a wrap: the counter passed 2^32 */\n",
     "", "liveunit", None, ["live: 32-bit wrap is a delta", "live: 32-bit wrap gives the true rate, not a reset"]),
    ("live_decrease_not_reset", "ngd_live.c", "\tif (cur >= prev) { *d = cur - prev; return 1; }\n\treturn -1;",
     "\t*d = cur - prev;\n\treturn 1;", "liveunit", None, ["live: 64-bit decrease is a reset"]),
    ("live_slow_gauge_last", "ngd_live.c", "\t\tcase NGD_LK_GAUGE: out[r] = mean(A->sum[r], A->cnt[r]); break;",
     "\t\tcase NGD_LK_GAUGE: out[r] = A->cnt[r] ? A->last[r] : NGD_LIVE_NULL; (void)mean; break;", "liveunit", None,
     ["live: SLOW gauge = mean of the FAST samples (30.5 rounds to 31)"]),
    ("live_slow_rate_last", "ngd_live.c", "\t\t\t\tif (out[r] != NGD_LIVE_NULL) { A->num[r] += da * w->mul; A->den[r] += den; }",
     "\t\t\t\tif (out[r] != NGD_LIVE_NULL) { A->num[r] = da * w->mul; A->den[r] = den; }", "liveunit", None,
     ["live: SLOW rate = the minute's average (total delta / total time)"]),
    ("live_ring_no_cap", "ngd_live.c", "\tif (R->n < R->cap) R->n++;", "\tR->n++;", "liveunit", None,
     ["live: FAST ring capped at 300, seq counts every sample"]),
    ("live_ring_newest_first", "ngd_live.c", "\treturn (R->head + R->cap - R->n + k) % R->cap;",
     "\treturn (R->head + R->cap - 1u - k) % R->cap;", "liveunit", None, ["live: ring order oldest first, the 5 oldest dropped"]),
    ("live_cli_suffix_match", "ngd_live.c", "\t\tif (p != reply && !is_sep(p[-1])) continue;         /* \"xfield=\" is not \"field=\" */\n",
     "", "liveunit", None, ["live: cli field= not a suffix match"]),
    ("live_reset_not_refused", "ngd_live.c", "\tif (c->reset_arg >= 0 && c->args[(u8)c->reset_arg] != 0) return -1;\n", "",
     "liveunit", None, ["live: a non-zero reset mask is refused"]),
    ("live_key_renamed", "ngd_live.c", "\tR(\"mem.free_kb\",", "\tR(\"mem.freekb\",", "livegold", None,
     ["golden.ids_equal_schema"]),
    # TASKS #498 phase 5 (DESIGN §17.2): the per-GEM rows read only the indices in use; "in use" = a frame counted either way
    ("live_gem_gate_off", "ngd_live_sys.c", "\t\tif (!ngd_live_row_gem_ok(w, inv.gem_in_use)) continue;", "", "live", "lv_basic",
     ["live.gem_read_only_in_use"]),
    ("live_gem_all_in_use", "ngd_live_sys.c", "ngd_live_gem_used(clibuf, &used) && used) inv.gem_in_use",
     "ngd_live_gem_used(clibuf, &used)) inv.gem_in_use", "live", "lv_basic", ["live.inventory_gem_in_use"]),
    ("live_gem_not_kept", "ngd_live.c", "GEM(0, K),", "GEM(0, 0),", "livegold", None, ["golden.slow_ids_equal_schema"]),
    # W629: GEM peaks (window guard, the peak-only reads without a page), the optic seed (servo derivation, the call), PEs 4-5
    ("live_peak_short_window", "ngd_live.c", "db >= NGD_LIVE_PEAK_MIN_WIN_MS &&", "db &&", "liveunit", None,
     ["live: peak: the highest 1 s rate, its end time and window (the 200 ms spike ignored, the reset ignored)"]),
    ("live_peak_no_background", "ngd_live_sys.c", "} else if (!L.fast_on && L.peak_watch && now >= L.peak_due) {",
     "} else if (0) {", "live", "lv_peak", ["live.peak_reads_without_page"]),
    ("live_pe_four_only", "ngd_live.c", "for (u32 q = 0; q < NGD_LIVE_PES; q++) {", "for (u32 q = 0; q < 4u; q++) {", "liveunit",
     None, ["live: 6 PEs: pe.4 = 750, pe.5 = 100, the mean (1000+0+500+0+750+100)/6 = 392"]),
    ("ev_seed_servo_any_mode", "ngd_ev.c", "m->opt_mode == NGD_OPT_MODE_BOSA &&", "", "unit", None,
     ["ev: seed: mode BOSA_2 = no servo"]),
    # TASKS #538 (W649): (b) the PLOAM entries the ring loses near a state change are kept; (c) the driver's state clock
    ("ev_kept_never", "ngd_ev.c", "if (m->pl_n >= NGD_EV_PL_N && near_change(m, m->pl_n - NGD_EV_PL_N))",
     "if (0 && near_change(m, m->pl_n - NGD_EV_PL_N))", "unit", None,
     ["ev: the message that caused a state change survives the re-activation burst (r605)",
      "ev: kept = the 8 entries before and the 8 after a state change"]),
    ("ev_kept_initial_counts", "ngd_ev.c", "if (!t->initial && seq + NGD_EV_PL_BEFORE", "if (seq + NGD_EV_PL_BEFORE", "unit", None,
     ["ev: the initial state read keeps nothing"]),
    ("ev_kept_no_after", "ngd_ev.c", "seq < t->pl_seq + NGD_EV_PL_AFTER", "seq < t->pl_seq", "unit", None,
     ["ev: kept = the 8 entries before and the 8 after a state change"]),
    ("ev_kept_seq_not_recorded", "ngd_ev.c", "\te->pl_seq = m->pl_n;\n", "", "unit", None,
     ["ev: the message that caused a state change survives the re-activation burst (r605)"]),
    ("ev_kept_not_published", "ngd_ev.c", "\t\tploam_json(sb, &m->plk[i]);", "\t\t(void)i; sb_puts(sb, \"null\");", "events", "ev_kept",
     ["events.kept_survives_burst"]),
    ("ev_driver_mono_no_skew", "ngd_ev.h", "#define NGD_DRV_MS_SKEW 300000u", "#define NGD_DRV_MS_SKEW 0u", "unit", None,
     ["ev: driver clock: r605's two O5 entries land 3 / 24 ms before their reads", "ev: timeline json: driver_ms + driver_mono_ms"]),
    ("ev_driver_mono_no_clamp", "ngd_ev.c", "\t\t*out = read_ms;\n\t\treturn true;", "\t\treturn false;", "unit", None,
     ["ev: driver clock: a stamp a tick after the read is the read"]),
    ("ev_seed_not_called", "omci_ngd.c", "\t\t\toptic_seed(fd, now);\n", "\t\t\t(void)optic_seed;\n", "events", "ev_seed", ["events.seed_values"]),
    ("live_gem_used_rx_only", "ngd_live.c", "\t*used = rf != 0 || tf != 0;", "\t*used = rf != 0;", "liveunit", None,
     ["live: gem: in use = a frame counted either way"]),
    # W638 (port_scoping/a4_specs/W638_measurable_gaps.md §12): the measurable "gaps"
    ("live_irq_pm_iowait", "ngd_live.c", "\t*irq = f[5] + f[6];", "\t*irq = f[4] + f[5];", "liveunit", None,
     ["live: w638: /proc/stat irq + softirq = 7 + 3, total 970"]),
    ("live_speed_1g_for_2g5", "ngd_live.c", "{ 0, 0, 10, 100, 1000, 2500 };", "{ 0, 0, 10, 100, 1000, 1000 };", "liveunit", None,
     ["live: w638: lanpsg link_status 0..5 -> 0 0 10 100 1000 2500 Mbit/s, 255 / 6 / -1 null"]),
    ("live_isr_ticks_not_us", "ngd_live.c", "\t\t\t*us = v;\n", "\t\t\t*us = ticks + 0 * v;\n", "liveunit", None,
     ["live: w638: isr max: gtc_ds 205 us, tmu 10000 us (the %7s name right-aligned)"]),
    ("live_irq_secondary_thread", "ngd_live.c", "\treturn *p == '-' && *name && str_eq(p + 1, name);",
     "\treturn *p == '-' && *name && (str_eq(p + 1, name) || (str_startswith(p + 1, \"s-\") && str_eq(p + 3, name)));",
     "liveunit", None, ["live: w638: irq thread comm: irq/<n>-<name> only"]),
    ("live_grant_w64", "ngd_live.c", "W32, F, NGD_OP_INT, K | NGD_LIVE_F_PEAK, 8, 1000, \"tx_gem_bytes_total\"",
     "W64, F, NGD_OP_INT, K | NGD_LIVE_F_PEAK, 8, 1000, \"tx_gem_bytes_total\"", "live", "lv_basic",
     ["live.w638_grant_wrap_not_a_reset"]),
    ("live_irqth_no_walk", "ngd_live_sys.c", "\tirqth_walk();\n\treturn irqth[i].pid > 0", "\t(void)irqth_walk;\n\treturn irqth[i].pid > 0",
     "live", "lv_basic", ["live.values_1b", "live.w638_rates"]),
    ("live_onust_not_read", "ngd_live_sys.c",
     "\t\t\tif (sc.nonust > 0) ok = ngd_live_isr_max_us(onustbuf, (u32)sc.nonust, w->key, &a);", "", "live", "lv_basic",
     ["live.values_1b"]),
    # W659 (TASKS #546): W653's views — pe_live tse*/fsqm_peak* (B38/B40) and gtc_alarm (B39): the parsers and null rules
    # (kind "liveunit": t_w659), the registry's SLOW set, and the gtc_alarm read's wiring (kind "live": lv_views)
    ("w659_tse_idle_as_busy", "ngd_live.c", "*v = (s64)(((u64)(ns - pe->tse_idle[t]) * 1000u + ns / 2u) / ns);",
     "*v = (s64)(((u64)pe->tse_idle[t] * 1000u + ns / 2u) / ns);", "liveunit", None,
     ["live: w659: tse busy per mille = (samples - idle) x 1000 / samples: 1000 0 500 999"]),
    ("w659_tse_idle_over_samples", "ngd_live.c", " || pe->tse_idle[t] > ns) return false;", ") return false;", "liveunit", None,
     ["live: w659: tse: a missing line, idle > samples, TSE 6: null"]),
    ("w659_fsqm_off_publishes_0", "ngd_live.c", "!pe->fsqm[NGD_LIVE_FQ_STATE] || !pe->fsqm[NGD_LIVE_FQ_POOL] ||", "", "liveunit",
     None, ["live: w659: fsqm never armed (state OFF, pool 0): state 0, every reading null (not 0)"]),
    ("w659_pe_cut_line_parsed", "ngd_live.c",
     "\t\tif (j >= n) break;                            /* W659: a last line without its '\\n' was cut by the read: not parsed */\n",
     "", "liveunit", None, ["live: w659: pe_live: a last line cut by the read is not parsed"]),
    ("w659_ga_cut_line_parsed", "ngd_live.c",
     "\t\tif (j >= n) break;                            /* a last line without its '\\n': cut by the read, not parsed */\n",
     "", "liveunit", None, ["live: w659: gtc_alarm: a last line cut by the read is not parsed"]),
    ("w659_ga_long_line_truncated", "ngd_live.c", "if (j - i >= sizeof line) { i = j + 1u; continue; }",
     "if (j - i >= sizeof line) j = i + (u32)sizeof line - 1u;", "liveunit", None,
     ["live: w659: gtc_alarm: an over-long line is skipped whole (never read truncated); 0x hex accepted"]),
    ("w659_ga_level_raw_word", "ngd_live.c", "\t\t*v = ga->lvl[f] != 0;", "\t\t*v = (s32)ga->lvl[f];", "liveunit", None,
     ["live: w659: loss_of_allocation (the BWMSTAT word 0x80000001) is 1, never negative"]),
    ("w659_ga_sets_no_latch", "ngd_live.c", "*v = (ga->acks[f] + (ga->latch[f] ? 1u : 0u)) & 0x7fffffffu;",
     "*v = ga->acks[f] & 0x7fffffffu;", "liveunit", None,
     ["live: w659: sets = acks + latch (sig_fail 3 + 1, loss_of_gem_frame 0 + 1)"]),
    ("w659_ga_sets_no_mask", "ngd_live.c", "*v = (ga->acks[f] + (ga->latch[f] ? 1u : 0u)) & 0x7fffffffu;",
     "*v = ga->acks[f] + (ga->latch[f] ? 1u : 0u);", "liveunit", None,
     ["live: w659: sets mod 2^31: acks 0x80000005 + latch = 6 (never a value an s32 sample reads as null)"]),
    ("w659_alarm_sets_not_slow", "ngd_live.c", "R(\"alarm.sets\",         ST, NGD_LS_GTC_ALARM, 0, F, NGD_OP_GA_SETS_ALL, K,",
     "R(\"alarm.sets\",         ST, NGD_LS_GTC_ALARM, 0, F, NGD_OP_GA_SETS_ALL, 0,", "liveunit", None,
     ["live: w659: SLOW ring: fsqm.peak_used, alarm.any, alarm.sets; the K set fills NGD_LIVE_SLOW_COLS exactly (none dropped)"]),
    ("w659_gtc_alarm_not_parsed", "ngd_live_sys.c",
     "\t\tif (sc->ngtca > 0) ngd_live_ga_parse(gtcabuf, (u32)sc->ngtca, &sc->ga);\n", "", "live", "lv_views",
     ["live.w659_values"]),
    # W659 §6 (TASKS #546): /proc/driver/onu/tcont_grant — the all-or-nothing parser and the object (kind "liveunit": t_tcg), the
    # worker thread's schedule, staleness and the loop never blocking (kind "live": lv_tcg)
    ("tcg_ids_not_checked", "ngd_live.c", " || h[TCG_IDS] != g->n) return false;", ") return false;", "liveunit", None,
     ["live: tcg: empty, samples=0, a cut line, ids != records, a missing header / record key, an out-of-range value, a record before the header, a header after the records: all null"]),
    ("tcg_samples0_present", "ngd_live.c", "if (hdr != (1u << TCG_NHDR) - 1u || !h[TCG_SAMPLES] ||", "if (hdr != (1u << TCG_NHDR) - 1u ||",
     "liveunit", None, ["live: tcg: empty, samples=0, a cut line, ids != records, a missing header / record key, an out-of-range value, a record before the header, a header after the records: all null"]),
    ("tcg_cut_line_parsed", "ngd_live.c", "\t\tif (j >= n || j - i >= sizeof line) return false;   /* cut by the read, or not this format */",
     "\t\tif (j - i >= sizeof line) return false;", "liveunit", None, ["live: tcg: empty, samples=0, a cut line, ids != records, a missing header / record key, an out-of-range value, a record before the header, a header after the records: all null"]),
    ("tcg_kbps_no_bits", "ngd_live.c", ": (bps * 8u + 500u) / 1000u;", ": (bps + 500u) / 1000u;", "liveunit", None,
     ["live: tcg: per Alloc-ID: slot, omcc, share 1000 per mille, kbit/s = bytes_per_s x 8 / 1000; the sum 61440+6400+1280"]),
    ("tcg_slot32_a_number", "ngd_live.c", "\t\tif (r->slot < 32u) sb_printf", "\t\tif (r->slot <= 32u) sb_printf", "liveunit", None,
     ["live: tcg: torn-heavy, changed, slot 32 = null, hits > samples = share > 1000"]),
    # W837: the drain latency under the guardian's grace while FAST runs — a FAST sample that BLOCKS the loop 300 ms (what a
    # blocking source read in the loop would do). live_sbx corrects each sample by the host's run-queue wait (host_starve.py),
    # so this must FAIL at any load: blocked time is not run-queue wait
    ("live_fast_blocks_loop", "ngd_live_sys.c", "\tread_raw(&L, &raw, mask, 0);\n\tngd_live_compute(&L, &raw, v);",
     "\tread_raw(&L, &raw, mask, 0);\n\tmono_sleep_ms(300);\n\tngd_live_compute(&L, &raw, v);", "live", "lv_latency",
     ["live.latency_under_grace", "live.latency_no_suspension"]),
    ("tcg_stale_published", "ngd_live_sys.c", "if (!tcg_have || mono_ms() > tcg_t_ms + 2u * NGD_LIVE_SLOW_MS)", "if (!tcg_have)",
     "live", "lv_tcg", ["live.tcg_stuck_read_goes_null"]),
    ("tcg_loop_waits_for_the_read", "ngd_live_sys.c", "\t\t\ttcg_busy = true;\n\t\t\ttcg_req_ms = now;\n",
     "\t\t\ttcg_busy = true;\n\t\t\ttcg_req_ms = now;\n\t\t\tio_poll_one(tcg_done[0], 0x001 /* POLLIN: ngd_live_sys.c includes no <poll.h> */, mono_ms() + 5000);\n",
     "live", "lv_tcg", ["live.tcg_blocking_read_off_the_loop"]),
    ("tcg_requested_at_the_tick", "ngd_live.h", "#define NGD_TCG_LEAD_MS 1500u", "#define NGD_TCG_LEAD_MS 0u", "live", "lv_tcg",
     ["live.tcg_read_just_before_the_slow_tick"]),
    ("tcg_absent_keeps_old", "ngd_live_sys.c", "tcg_have = tcg_len > 0 && ngd_tcg_parse(tcg_txt, (u32)tcg_len, &tcg_res);",
     "tcg_have = (tcg_len > 0 && ngd_tcg_parse(tcg_txt, (u32)tcg_len, &tcg_res)) || tcg_have;", "live", "lv_tcg",
     ["live.tcg_absent_null"]),
    # W1179 (TASKS #626): the driver's SStart / SStop range per Alloc-ID (patch 999zzzzzzzzzzzzz4) — parsed, all-or-nothing,
    # carried into the object; and the read buffer holds the driver's widest file
    ("tcg_range_dropped", "ngd_live.c", "\t\t\tr->have_range = have >> TCR_N != 0;", "\t\t\tr->have_range = false;", "liveunit", None,
     ["live: tcg: the range tokens parsed; a record without them (an older driver, or hits 0) has no range",
      "live: tcg: the range in the object; null where the driver printed none"]),
    ("tcg_range_not_rendered", "ngd_live.c", "\t\tif (r->have_range)                            /* W1179:",
     "\t\tif (0 && r->have_range)                            /* W1179:", "liveunit", None,
     ["live: tcg: the range in the object; null where the driver printed none"]),
    ("tcg_range_partial_accepted", "ngd_live.c", "(have >> TCR_N != 0xfu || !x[TCR_HITS] ||", "(!x[TCR_HITS] ||", "liveunit", None,
     ["live: tcg: a partial range, a range on hits 0, min > max, a stop beyond the frame: all null; the whole range up to 19439 parses"]),
    ("tcg_range_on_hits0", "ngd_live.c", " || !x[TCR_HITS] || x[TCR_SS0]", " || x[TCR_SS0]", "liveunit", None,
     ["live: tcg: a partial range, a range on hits 0, min > max, a stop beyond the frame: all null; the whole range up to 19439 parses"]),
    ("tcg_range_min_above_max","ngd_live.c", " || x[TCR_SS0] > x[TCR_SS1] || x[TCR_SP0] > x[TCR_SP1]))", "))", "liveunit", None,
     ["live: tcg: a partial range, a range on hits 0, min > max, a stop beyond the frame: all null; the whole range up to 19439 parses"]),
    ("tcg_range_keys_unknown", "ngd_live.c", "\t\t\t\tk = tcg_kv(p, e, tcg_rec, TCR_ALL, &v);", "\t\t\t\tk = tcg_kv(p, e, tcg_rec, TCR_N, &v);",
     "liveunit", None, ["live: tcg: the range tokens parsed; a record without them (an older driver, or hits 0) has no range"]),
    ("tcg_read_buffer_4k", "ngd_live_sys.c", "static char tcg_txt[NGD_TCG_FILE];", "static char tcg_txt[4096];", "live", "lv_tcg",
     ["live.tcg_wide_file"]),
    # W650 (TASKS #546): the upload shapers' state — ngd_shaper.c (kind "liveunit": t_shaper's fake GPE) and its wiring (kind "live":
    # live_sbx.py lv_shaper). No mutant for the yield every 8 commands: the sandbox's scan takes ~6 ms, below anything a drain
    # latency check can tell apart (W650 §tests)
    ("sh_index_unbounded", "ngd_shaper.c", "\tif (arg >= sh_verbs[i].bound) return -1;", "", "liveunit", None,
     ["live: shaper: the builder bounds every index (gpetbssg < 256: the read-only bound)"]),
    ("sh_throttle_and", "ngd_shaper.c", "(w[NGD_SH_PASS0] == 0 || w[NGD_SH_PASS1] == 0)", "(w[NGD_SH_PASS0] == 0 && w[NGD_SH_PASS1] == 0)",
     "liveunit", None, ["live: shaper: QOSL > 0 and PASS1 == 0 is throttling"]),
    ("sh_throttle_no_qosl", "ngd_shaper.c", "return w[NGD_SH_QOSL] > 0 && (", "return (", "liveunit", None,
     ["live: shaper: an empty bucket with nothing waiting is not throttling"]),
    ("sh_stub_measurable", "ngd_shaper.c", "\tif (!any) return -1;", "\t(void)any;", "liveunit", None,
     ["live: shaper: the all-zero reply (7.5.1) is not measurable", "live: shaper: on 7.5.1 (all words zero) nothing is measurable"]),
    ("sh_select_all", "ngd_shaper.c", "\t\tif (!capped && tc < 0) continue;", "\t\t(void)capped;", "liveunit", None,
     ["live: shaper: listed = capped or on an upstream queue (0 1 2; not 3 4 5)"]),
    ("sh_preempt_port_ignored", "ngd_shaper.c", "(S->tc_reg[i] == t[1] || S->tc_pre[i] == t[1])", "S->tc_reg[i] == t[1]",
     "liveunit", None, ["live: shaper: queue and T-CONT attribution (the preempt port counts), rates from gpetbscg"]),
    ("sh_window_unmasked", "ngd_shaper.c", "\t\te->hs = ((e->hs << 1) | (e->thr >= 0)) & mask;", "\t\te->hs = (e->hs << 1) | (e->thr >= 0);",
     "liveunit", None, ["live: shaper: the last hour = the last 60 ticks (50 of them throttling)"]),
    ("sh_no_periodic_rescan", "ngd_shaper.c", " || S->since_scan >= NGD_SH_RESCAN_TICKS", "", "liveunit", None,
     ["live: shaper: a rescan every 10 ticks"]),
    ("sh_owed_forever", "ngd_shaper.c", "\t\t\tif (S->rescan_owed) S->rescan_owed--;\n", "", "liveunit", None,
     ["live: shaper: after a MIB reset a scan at each of the next 3 ticks, then none"]),
    ("sh_counters_lost_on_rescan", "ngd_shaper.c", "\t\t\t\t*e = S->e[j];\n", "\t\t\t\t(void)j;\n", "liveunit", None,
     ["live: shaper: since-start counters across rescans (same index)"]),
    ("sh_reply_index_unchecked", "ngd_shaper.c", "!num(S->reply, \"index\", &idx) || idx != e->idx", "!num(S->reply, \"index\", &idx)",
     "liveunit", None, ["live: shaper: a failed read is null and named in errors"]),
    ("sh_scan_index_unchecked", "ngd_shaper.c", "!fields(S, \"gpetbscg\", cf, v, 7) || v[0] != i || v[1] != 1",
     "!fields(S, \"gpetbscg\", cf, v, 7) || v[1] != 1", "liveunit", None,
     ["live: shaper: only an index the scan confirmed is ever read"]),
    ("sh_fill_scale", "ngd_shaper.c", "(u64)tbc * 1000u / size", "(u64)tbc * 100u / size", "liveunit", None,
     ["live: shaper: json of a throttling shaper (fill per mille of cbs / pbs)"]),
    ("sh_old_list_dropped", "ngd_shaper.c", "\tif (S->dead) return false;\n\tselect_list(S);", "\tselect_list(S);\n\tif (S->dead) return false;",
     "liveunit", None, ["live: shaper: a dead transport keeps the list, owes the scan, sends nothing more"]),
    ("sh_not_sampled", "ngd_live_sys.c", "\tshaper_tick(now);                                 /* W650", "\t(void)shaper_tick;  /* W650",
     "live", "lv_shaper", ["live.shaper_listed", "live.shaper_verdicts"]),
    ("sh_not_rendered", "ngd_live_sys.c", "\tL.slow_extra = ngd_sh_body_hook;\n", "", "live", "lv_shaper",
     ["live.shaper_schema", "live.shaper_listed"]),
    ("sh_no_rescan_on_reset", "omci_ngd.c", "\t\tngd_live_shaper_rescan();", "\t\t(void)0;", "live", "lv_shaper",
     ["live.shaper_rescan_after_mib_reset"]),
    # r626 (W713 F2/P3): events.json — material changes within 5 s, counters lazily, at once on SIGUSR2
    ("ev_counters_material", "ngd_ev.c", "\tm->lazy = true;                                /* the counters moved; the cases below mark what is MATERIAL */\n\tif (overflow)",
     "\tm->dirty = true;\n\tif (overflow)", "events", "ev_lazy", ["events.counters_lazy"]),
    ("ev_lazy_never_written", "omci_ngd.c", "\t\telse if (evm.lazy && mono_ms() >= MAX(ev_lazy_due(), ev_pub_next_ms)) events_publish(false);\n", "",
     "events", "ev_lazy", ["events.counters_within_lazy"]),
    ("ev_sigusr2_ignored", "omci_ngd.c", "\t\t\telse if (sig == SIGUSR2) flush = true;", "",
     "events", "ev_lazy", ["events.sigusr2_flush"]),
    ("ev_watched_ignored", "ngd_live_sys.c", "\treturn L.fast_on;\n", "\treturn L.fast_on && 0;\n", "live", "lv_events_watched",
     ["live.events_counters_when_watched"]),
    ("ev_new_entry_lazy", "ngd_ev.c", "\tm->dirty = true;                               /* a new entry: material */", "",
     "unit", None, ["lazy: a new PLOAM entry is material"]),
    ("ev_run_decode_lazy", "ngd_ev.c", "\t\tif (!pl_same_decode(e, &n) && !(n.dir == NGD_DIR_US && n.id == 0x08u)) m->dirty = true;", "",
     "unit", None, ["lazy: a run whose decode changed is material"]),
    ("ev_rei_material", "ngd_ev.c", "\t\tif (!pl_same_decode(o, &n) && n.id != 0x08u) m->dirty = true;", "\t\tif (!pl_same_decode(o, &n)) m->dirty = true;",
     "unit", None, ["lazy: REI's changing error count is a counter"]),
    ("ev_servo_lazy", "ngd_ev.c", "\tif (!el || len < 8u) { d->malformed++; m->lazy = true; return true; }\n\tid = get_be32(el);\n\tplen = get_be32(el + 4);\n\tp = el + 8;\n\tif (plen != len - 8u) { d->malformed++; m->lazy = true; return true; }\n\tif (id >= NGD_OPT_EV_IDS",
     "\tm->lazy = true;\n\tif (!el || len < 8u) { d->malformed++; m->lazy = true; return true; }\n\tid = get_be32(el);\n\tplen = get_be32(el + 4);\n\tp = el + 8;\n\tif (plen != len - 8u) { d->malformed++; m->lazy = true; return true; }\n\tif (id >= NGD_OPT_EV_IDS",
     "unit", None, ["lazy: servo ticks are never a reason to write"]),
    # r626 (W713 F7/P7): the SLOW ring lives in live_slow.bin (version 2, mapped), its time written last, the header committed
    ("live2_time_first", "ngd_live.c", "\tR->t[i] = NGD_LIVE_T_TORN;\n", "\tR->t[i] = t_ms;\n",
     "liveunit", None, ["live2: a sample's time is written LAST (the torn marker while its values are written)"]),
    ("live2_oldest_kept", "ngd_live.c", "\t\tif (a > b) n--;", "\t\tif (0 && a > b) n--;", "liveunit", None,
     ["live2: a torn oldest record is dropped, the rest kept", "live2: an uncommitted sample over the oldest is dropped"]),
    ("live2_gen_ignored", "ngd_live.c", "if ((gen & 1u) || n > R->cap", "if ((gen & 0u) || n > R->cap",
     "liveunit", None, ["live2: a header being committed: not attached"]),
    ("live2_other_boot", "ngd_live.c", "if (x == NGD_LIVE_T_TORN || x < prev || x > now_ms) return -1;",
     "if (x == NGD_LIVE_T_TORN || x < prev) return -1;", "liveunit", None, ["live2: a sample later than uptime: not this boot"]),
    ("live2_no_commit", "ngd_live_sys.c", "\tif (bin_map) ngd_live_bin2_commit(bin_map, &L.slow);\n", "",
     "live", "lv_restart", ["live.slow_restored"]),
    ("live2_not_attached", "ngd_live_sys.c", "\t\t\tint a = ngd_live_bin2_attach(&L, p, len, now_ms);",
     "\t\t\tint a = -1;", "live", "lv_restart", ["live.slow_restored"]),
    # r626 (W713 F6/P6): the wake-up's parts yield and are measured (the spawn worker went with the engine, TASKS #672)
    ("guard_age_wraps", "ngd.h", "\treturn (s32)age < 0 ? 0u : age;", "\treturn age;", "ngdunit", None,
     ["guard age: a beat ahead of the clock is 0, never a wrapped 2^32"]),
    ("wake_no_yield", "omci_ngd.c", "\tif (now - yield_t >= NGD_YIELD_MS) {\n\t\tlive_yield();", "\tif (now - yield_t >= NGD_YIELD_MS) {\n",
     "events", "ev_slow_wake", ["events.slow_wake_no_suspension"]),
    ("wake_slow_not_counted", "omci_ngd.c", "\t\tw->wake_slow++;\n", "", "events", "ev_slow_wake", ["events.slow_wake_counted"]),
    ("wake_phase_not_attributed", "omci_ngd.c", "\tif (d >= ph_max_ms) {", "\tif (0) {", "events", "ev_slow_wake",
     ["events.slow_wake_counted"]),
    # W808: SIGUSR1's ngd.json write is not held by the 5-s rate limit (json.sigusr1_immediate measures it on the mtimes)
    ("json_dump_rate_limited", "omci_ngd.c", "\t\tif (dump) json_publish(true);",
     "\t\tif (dump && mono_ms() >= pub_next_ms) json_publish(true);", "sbx", "json", ["json.sigusr1_immediate"]),
    # TASKS #592 (W768): the refusal tally (ngd.h) — "ngdunit" = test/ngd_test.c t_tally. TASKS #632 N2.7: the tally is OUR omcid's
    # (omci_stats.json, omcid_sys_stats.c) on these same pure functions; the daemon's own instance / publication rows went with it
    ("tally_reset_keeps_writes", "ngd_pure.c", "\t\tif (!tally_write(t->e[i].action)) t->e[k++] = t->e[i];", "\t\tt->e[k++] = t->e[i];", "ngdunit", None,
     ["tally: a MIB reset ends the cycle — its writes forgotten (also those read only now), the reads kept"]),
    ("tally_reset_same_step_write", "ngd_pure.c", "\t\ttally_read(t, pg, t->cycle_s + 1u);", "\t\ttally_read(t, pg, 0u);", "ngdunit", None,
     ["tally: a MIB reset ends the cycle — its writes forgotten (also those read only now), the reads kept",
      "tally: a late look after a reset keeps the writes stamped after the reset's step"]),
    ("tally_reset_drops_new_writes", "ngd_pure.c", "\t\ttally_read(t, pg, t->cycle_s + 1u);", "\t\ttally_read(t, pg, 0xffffffffu);",
     "ngdunit", None, ["tally: a late look after a reset keeps the writes stamped after the reset's step"]),
    ("tally_evicts_writes", "ngd_pure.c", "if (!tally_write(t->e[i].action) && (victim == NGD_TALLY_N", "if ((victim == NGD_TALLY_N",
     "ngdunit", None, ["tally: full of the cycle's writes — the new answer is dropped, no write is evicted"]),
    ("tally_overrun_silent", "ngd_pure.c", "\t\tt->lost += head - n - OMIO_ERR_SLOTS;\n", "", "ngdunit", None,
     ["tally: an overrun counts the lost records"]),
    ("tally_busy_counted", "ngd_pure.c", "res == 0u || res == 6u || res > 15u) continue;\n\t\tif (tally_write",
     "res == 0u || res > 15u) continue;\n\t\tif (tally_write", "ngdunit", None,
     ["tally: the probes before the MIB reset are kept (reads), busy and downstream are not counted"]),
    ("tally_first_look_complete", "ngd_pure.c", "t->partial = head != 0u || resets != 0u;", "t->partial = false;", "ngdunit", None,
     ["tally: a late first look is partial and keeps the cycle's writes only"]),
    ("tally_baseline_partial", "ngd_pure.c", "\tt->partial = false;\n\tt->resets_seen = resets;", "\tt->partial = true;\n\tt->resets_seen = resets;",
     "ngdunit", None, ["tally baseline: the ring so far is not this process's"]),
    ("tally_baseline_counts_old", "ngd_pure.c", "\tt->err_seen = pg->err_head;\n\tt->gen++;",
     "\tt->err_seen = 0;\n\tt->gen++;", "ngdunit", None, ["tally baseline: then counted"]),
    # TASKS #632 N2.7 (W828): what this daemon learns of omcid comes from omcid's ubus object (ngd_ubus.c) and its events
    # (ngd_omcid_event) — the documents' rows (omcid.json's olt / recipe_cycle, recipe.json, rules.json, the stats page's resets)
    # went with that code
    ("omcid_instance_ignored", "ngd_pure.c", "\tif (!pid || pid == s->last_pid) return 0;", "\treturn 0;", "sbx", "main",
     ["omcid.instance", "omcid.instance_logged"]),
    ("olt_needs_known", "ngd_pure.c", "\tif (!known) return 0;\n\ts->olts++;", "\ts->olts++;", "ngdunit", None,
     ["state olt: a Set before the vendor is known: the attribute it names only"]),
    ("olt_replay_counted", "ngd_pure.c", "\t\tif (!str_eq(ev->word, \"olt\")) return 0;    /* an rmr / simulate", "\t\t/* an rmr / simulate",
     "sbx", "main", ["olt.replay_not_counted"]),
    ("reset_not_olt_counted", "ngd_pure.c", "\t\tif (!str_eq(ev->word, \"olt\")) return 0;    /* a re-registration's",
     "\t\t/* a re-registration's", "sbx", "main", ["reset.not_olt_not_counted"]),
    ("reset_not_counted", "ngd_pure.c", "\t\ts->resets++;\n", "", "sbx", "main", ["reset.counted"]),
    ("omcid_doc_foreign_taken", "ngd_pure.c", "!find_n(doc, len, \"\\\"tool\\\":\\\"omcid\\\"\") || ", "", "ngdunit", None,
     ["omcid.json: another tool's document is refused"]),
    # W1224: a member written as a constant coming back (the deleted engine's object) is caught
    ("constant_member_back", "ngd_pure.c", "\tomng_json_bool(sb, in->trace_enabled != 0);\n\tsb_putc(sb, '}');\n",
     "\tomng_json_bool(sb, in->trace_enabled != 0);\n\tsb_putc(sb, '}');\n\tsb_puts(sb, \",\\\"engine\\\":{}\");\n", "sbx", "json",
     ["json.at_start"]),
    ("ub_events_dropped", "ngd_ubus.c", "\tC.events[e.kind]++;\n\tif (g_fn)\n\t\tg_fn(&e);", "\tC.events[e.kind]++;",
     "sbx", "main", ["olt.counted", "reset.counted"]),
    ("ub_no_auto_subscribe", "ngd_ubus.c", "\tg_sub.new_obj_cb = new_obj_cb;\n", "\t(void)new_obj_cb;\n", "sbx", "main", ["omcid.subscribed", "omcid.instance"]),
    ("ub_up_not_handed", "ngd_ubus.c", "\tg_pend_up = true;                    /* handed over", "\t/* handed over",
     "sbx", "main", ["omcid.instance"]),
    ("ub_loss_unseen", "ngd_ubus.c", "\tif (!g_up || g_ctx.sock.eof) {\n\t\tC.lost++;", "\tif (0) {\n\t\tC.lost++;",
     "sbx", "reconnect", ["rc.ubusd_lost_logged"]),
    ("ub_no_reconnect", "omci_ngd.c", "\t\tub_tick(mono_ms());\n\t\tomcid_look();\n\t\twake_phase(\"ubus\");",
     "\t\tomcid_look();\n\t\twake_phase(\"ubus\");", "sbx", "reconnect", ["rc.reconnected"]),
    ("ub_no_sync_bound", "ngd_ubus.c", "\tt.it_value.tv_usec = (NGD_UB_SYNC_MS % 1000u) * 1000u;\n\tsetitimer(ITIMER_REAL, &t, NULL);",
     "\tt.it_value.tv_usec = (NGD_UB_SYNC_MS % 1000u) * 1000u;", "sbx", "reconnect", ["rc.wedged_ubusd_bounded"]),
    ("ub_down_not_noted", "ngd_pure.c", "\tcase NGD_UB_DOWN:\n\t\treturn NGD_OE_DOWN;", "\tcase NGD_UB_DOWN:\n\t\treturn 0;",
     "sbx", "reconnect", ["rc.omcid_gone_noted"]),
    # TASKS #632 W832: omci_stats.json read back at omcid's start (ngd_omci_parse) — "ngdunit" = test/ngd_test.c t_omci_parse; the
    # re-render proof is what refuses a document the renderer would not write, and the direction words count
    ("parse_no_proof", "ngd_pure.c", "\t\tif ((u32)(end - sec) < k || memcmp(sec, sb.buf, k))", "\t\tif ((u32)(end - sec) < k)",
     "ngdunit", None, ["parse: a derived sum that does not match its counters -> refused",
                       "parse: an action count that does not match `messages` -> refused"]),
    ("parse_direction_ignored", "ngd_pure.c", "\t\t\t} else if (lastn == 9u && !memcmp(last, \"direction\", 9)) {",
     "\t\t\t} else if (0) {", "ngdunit", None, ["parse: the maximal omci_stats.json reads back (16 errors, every counter 2^32-1)"]),
    ("parse_arak_split", "ngd_pure.c", "\t\td->arak[1] = v[i++];                                   /* ak = arak[1] + arak[3] */",
     "\t\td->arak[3] = v[i++];", "ngdunit", None,
     ["parse: AR / AK read as their sums (arak[3] folded: the document shows only ar = [2]+[3], ak = [1]+[3])"]),
    # TASKS #701 (W1097): the drop recorder. "dropunit" = test/ngd_drop_test.c on the host (the replayed 2026-11-03 drop, a day of
    # ring traffic, the bounds, a restart); "events" ev_drops = the daemon against the fake driver (the scan, the store's file,
    # the memory floor)
    ("drop_no_o5_trigger", "ngd_drop.c", "static bool tl_trigger(const struct ngd_ev_tl *e) { return !e->initial && e->prev == 5u && e->state != 5u; }",
     "static bool tl_trigger(const struct ngd_ev_tl *e) { return false && e; }", "dropunit", None,
     ["drop: trigger o5_exit 5 -> 2, two exits, the host link's two drops counted inside it"]),
    ("drop_no_prewindow", "ngd_drop.c", "\t\tif (m->pl[i % NGD_EV_PL_N].last_ms >= r->start_ms) put_pl(r, &m->pl[i % NGD_EV_PL_N], i + 1u);",
     "\t\t(void)i;", "dropunit", None,
     ["drop: the first Deactivate_ONU-ID (x3, ONU-ID 7, before the exit) is kept — the message the kept ring had lost on 2026-11-03"]),
    ("drop_counts_not_refreshed", "ngd_drop.c", "\t\t\t\tpl_copy(o, e, o->seq);\n\t\t\t\td->changed = true;",
     "\t\t\t\td->changed = true;", "dropunit", None,
     ["drop: the second Deactivate_ONU-ID run, copied at its first message, ends with its count (x3)"]),
    ("drop_no_extend", "ngd_drop.c", "\tif (e > r->end_ms) r->end_ms = e;", "\t(void)e;", "dropunit", None,
     ["drop: the window runs 60 s before the first exit to 120 s after the last"]),
    ("drop_replaces_slot0", "ngd_drop.c", "\t\t\tif (s->rec[i].state == NGD_DROP_CLOSED && (!oldest || s->rec[i].id < oldest)) {",
     "\t\t\tif (s->rec[i].state == NGD_DROP_CLOSED && (!oldest || i == 0)) {", "dropunit", None,
     ["drop: only the newest N records are kept (the oldest replaced)"]),
    ("drop_restart_unmarked", "ngd_drop.c", "\tif (s->open) s->rec[s->open - 1u].restarted = 1;", "", "dropunit", None,
     ["drop: the open record survives a restart and says so"]),
    ("drop_stream_not_merged", "ngd_drop.c", "static bool om_stream(u32 action) { return action == 12u || action == 14u || action == 20u || action == 26u; }",
     "static bool om_stream(u32 action) { return action == 12u; }", "dropunit", None,
     ["drop: 80 MIB upload next each way are ONE entry each way"]),
    ("drop_maker_is_the_digits", "ngd_ev.c", "\t\tmemcpy(n.maker, n.ident, 4);", "\t\tmemcpy(n.maker, n.ident + 4, 4);", "dropunit",
     None, ["drop: an Assign_ONU-ID says whether its serial was ours, with its maker code; the neighbour by its pseudonym (TASKS #786)"]),
    # TASKS #786: a neighbour's ONU-ID kept, its maker code lost (D40: diagnostic), its pseudonym lost, the table not kept across a
    # restart
    ("ev_neighbour_onu_id_kept", "ngd_ev.c", "\t\t\tif (id == 0x03u) n.info[0] = 0;    /* the neighbour's ONU-ID */", "", "unit", None,
     ["ev: neighbours named in the order seen, the same module the same letter across message types (TASKS #786)"]),
    ("ev_neighbour_maker_lost", "ngd_ev.c", "\t\t\tngd_nb_name(&m->nb, n.ident, nb);\n",
     "\t\t\tngd_nb_name(&m->nb, n.ident, nb);\n\t\t\tn.has_maker = 0;\n", "dropunit", None,
     ["drop: an Assign_ONU-ID says whether its serial was ours, with its maker code; the neighbour by its pseudonym (TASKS #786)"]),
    ("ev_neighbour_one_name", "ngd_ev.c", "\twhile (i < nb->n && nb->tag[i] != t) i++;", "\twhile (i < nb->n) i++;", "unit", None,
     ["ev: neighbours named in the order seen, the same module the same letter across message types (TASKS #786)"]),
    ("nb_not_saved", "omci_ngd.c", "\t\tif (evm.nb.n != nb_saved) nb_save();               /* TASKS #786: a neighbour named for the first time */",
     "", "events", "ev_drops", ["drops.neighbour_names_outlive_a_restart"]),
    ("drop_run_merges_targets", "ngd_ev.c", "\tbool sn_msg = n.dir == NGD_DIR_DS && (n.id == 0x02u || n.id == 0x03u || n.id == 0x06u);",
     "\tbool sn_msg = false && n.id;",
     "dropunit", None, ["drop: our Assign_ONU-ID and a neighbour's back to back stay separate entries (a run keeps one target)"]),
    ("drop_not_scanned_per_element", "omci_ngd.c",
     "\t\tngd_drop_scan(&drop, &evm, now, drop_wall_off());   /* TASKS #701: before the next element can lap a ring */", "",
     "events", "ev_drops", ["drops.one_record_closed"]),
    ("drop_floor_ignored", "omci_ngd.c", "\tif (!force && (!drop.changed || drop.mem_low || now < drop_pub_next_ms)) return;",
     "\tif (!force && (!drop.changed || now < drop_pub_next_ms)) return;", "events", "ev_drops",
     ["drops.floor_holds_the_document_then_publishes"]),
    ("drop_store_not_kept", "omci_ngd.c", "\t\t\tif (ngd_drop_attach(&drop, p, &evm, now)) {", "\t\t\tif (0) {", "events",
     "ev_drops", ["drops.restart_keeps_the_record"]),
    # W1184 (TASKS #739 item 7): the GTC error counters as totals since boot (the monitoring call's errors{})
    ("gtot_not_fed", "ngd_live_sys.c", "!strcmp(c->verb, \"gtctcg\")) gtot_feed();", "!strcmp(c->verb, \"gtctcgX\")) gtot_feed();",
     "live", "lv_restart", ["live.gtot_counts"]),
    ("gtot_not_restored", "ngd_live_sys.c", "\tif (n > 0 && ngd_gtot_restore(&G, gb, (u32)n, boot_id) && log)",
     "\tif (0 && n > 0 && ngd_gtot_restore(&G, gb, (u32)n, boot_id) && log)", "live", "lv_restart", ["live.gtot_carried_over"]),
    ("gtot_wrap_is_reset", "ngd_live.c", "if (v[i] < g->last[i] && (w >= 64u || d > (m >> 1))) {", "if (v[i] < g->last[i]) {",
     "liveunit", None, ["gtot: a 24-bit and a 32-bit wrap are counted on, not resets"]),
    ("gtot_reset_lost", "ngd_live.c", "\t\t\t\td = v[i];\n\t\t\t\treset = true;", "\t\t\t\td = 0;\n\t\t\t\treset = true;",
     "liveunit", None, ["gtot: a reset of the driver's counters counts the new values from 0: a total never goes down"]),
    ("gtot_width_ignored", "ngd_live.c", "\t\tv[i] = (u64)x & gtot_mask(ngd_gtot_fields[i].width);", "\t\tv[i] = (u64)x;",
     "liveunit", None, ["gtot: a field is read at its width (24 bits)"]),
    ("gtot_other_boot", "ngd_live.c", "\tif (!(boot_id[0] ? strlen(boot_id) == bl && !memcmp(b, boot_id, bl) : bl == 1u && *b == '-')) return false;",
     "\tif (0 && !(boot_id[0] ? strlen(boot_id) == bl && !memcmp(b, boot_id, bl) : bl == 1u && *b == '-')) return false;",
     "liveunit", None, ["gtot: another boot's line is refused"]),
    ("gtot_not_in_slow", "ngd_live.c", "\t\tif (L->slow_gtot) L->slow_gtot(o, L->slow_gtot_arg);", "\t\tif (0) L->slow_gtot(o, L->slow_gtot_arg);",
     "live", "lv_restart", ["live.gtot_counts"]),
    # W1269 (TASKS #771) / W1282 (TASKS #777 R6): the PON tree's upstream allocation — the extent, the latch's freshness, the class
    # over the REAL captures (test/tree_load_cases.h), the window, gtc_alarm's frm_range_* lines (kind "liveunit": t_tree, t_w659),
    # and the latch's wiring in the daemon (kind "live": lv_tree)
    ("tree_extent_no_plus1", "ngd_live.c", "\treturn (s32)((mx + 1u) * 1000u / NGD_TREE_FRAME_B);",
     "\treturn (s32)(mx * 1000u / NGD_TREE_FRAME_B);", "liveunit", None,
     ["live: tree: extent = (MAX + 1) x 1000 / 19440, floored"]),
    ("tree_min_above_max_kept", "ngd_live.c", "\tif (mn > mx || mx >= NGD_TREE_FRAME_B) return NGD_LIVE_NULL;",
     "\tif ((mn & 0u) || mx >= NGD_TREE_FRAME_B) return NGD_LIVE_NULL;", "liveunit", None,
     ["live: tree: no BW map since the reset, MAX past the frame, MIN above MAX: null"]),
    ("tree_stale_latch_counted", "ngd_live.c", "\tif (!have || age_ms > NGD_TREE_FRESH_MS) return;", "\tif (!have) return;",
     "liveunit", None, ["live: tree: a stale latch (the driver stopped resetting), no latch, or an invalid word is not counted"]),
    ("tree_fresh_exclusive", "ngd_live.c", "\tif (!have || age_ms > NGD_TREE_FRESH_MS) return;",
     "\tif (!have || age_ms >= NGD_TREE_FRESH_MS) return;", "liveunit", None,
     ["live: tree: a latch exactly FRESH_MS old still counts"]),
    ("tree_frm_line_unparsed", "ngd_live.c", "\t\t\tga->frm_have |= 1u << f;", "\t\t\tga->frm_have |= 0u << f;", "liveunit", None,
     ["live: w1282: gtc_alarm's frm_range_* lines parsed, the alarm fields unchanged"]),
    ("tree_floor_inclusive", "ngd_live.c", "\tif (pm < (s32)NGD_TREE_FLOOR_PM && T->n_low < 0xffffffffu) T->n_low++;",
     "\tif (pm <= (s32)NGD_TREE_FLOOR_PM && T->n_low < 0xffffffffu) T->n_low++;", "liveunit", None,
     ["live: tree: 990 per mille is at the frame end (the floor is not below it)"]),
    ("tree_varies_not_sticky", "ngd_live.c", "\tif (T->n_low) return NGD_TREE_VARIES;",
     "\tif (T->n_low && T->now_pm < (s32)NGD_TREE_FLOOR_PM) return NGD_TREE_VARIES;", "liveunit", None,
     ["live: tree: varies is sticky for the session", "live: tree: every real capture gets the class read off its values"]),
    ("tree_pin_no_span", "ngd_live.c", "T->last_ms - T->first_ms >= NGD_TREE_PIN_MS) return NGD_TREE_PINNED;",
     "T->last_ms >= T->first_ms) return NGD_TREE_PINNED;", "liveunit", None,
     ["live: tree: pinned needs PIN_MS between the first and the last read"]),
    ("tree_session_not_ended", "ngd_live.c", "\t\tmemset(T, 0, sizeof *T);\n\t\tT->now_pm = NGD_LIVE_NULL;\n\t\treturn;",
     "\t\tT->now_pm = NGD_LIVE_NULL;\n\t\treturn;", "liveunit", None,
     ["live: tree: out of O5: class, extent and window null", "live: tree: a new O5 session starts unknown"]),
    # (the captures hold no O5 -> out -> O5 sequence whose verdict the session's end changes: the synthetic rows carry it)
    ("tree_window_inclusive", "ngd_live.c", "now_ms - T->t[i] >= NGD_TREE_WIN_MS) continue;", "now_ms - T->t[i] > NGD_TREE_WIN_MS) continue;",
     "liveunit", None, ["live: tree: the window's highest, a read older than WIN_MS dropped"]),
    ("tree_max_in_slow_ring_off", "ngd_live.c", "\tR(\"pon.tree_us_max_pm\", ST, NGD_LS_TREE, 0, F, NGD_OP_TREE_MAX, K,",
     "\tR(\"pon.tree_us_max_pm\", ST, NGD_LS_TREE, 0, F, NGD_OP_TREE_MAX, 0,", "liveunit", None,
     ["live: tree: the three rows' wiring"]),
    ("tree_reads_running_period", "ngd_live_sys.c", "\tngd_tree_feed(&tree, t_ms, ploam, have, have ? sc->ga.frm[NGD_LIVE_GA_FRM_LAST] : 0u,",
     "\tngd_tree_feed(&tree, t_ms, ploam, have, have ? sc->ga.frm[NGD_LIVE_GA_FRM_NOW] : 0u,", "live", "lv_tree",
     ["live.tree_pinned"]),
    ("tree_latch_age_ignored", "ngd_live_sys.c", "\t\t      have ? sc->ga.frm[NGD_LIVE_GA_FRM_AGE] : 0u);", "\t\t      0u);", "live", "lv_tree",
     ["live.tree_stale_latch_null"]),
    ("tree_ploam_ignored", "ngd_live_sys.c", "be32_at(sc->ploam) <= 7u) ploam = (s32)be32_at(sc->ploam);\n\thave = gtca_get(sc)",
     "be32_at(sc->ploam) <= 7u) ploam = 5;\n\thave = gtca_get(sc)", "live", "lv_tree", ["live.tree_out_of_o5_null"]),
    ("tree_class_not_published", "ngd_live_sys.c", "\t\top == NGD_OP_TREE_CLASS ? ngd_tree_class(&tree) : NGD_LIVE_NULL;",
     "\t\tNGD_LIVE_NULL;", "live", "lv_tree", ["live.tree_pinned", "live.tree_varies"]),
]


class Broken(Exception):
    """a BROKEN line: printed where the serial loop printed it, then rc 2"""


def sh(cmd, cwd, timeout=600):
    p = subprocess.run(cmd, shell=True, cwd=cwd, capture_output=True, timeout=timeout)
    return p.returncode, (p.stdout + p.stderr).decode(errors="replace")


def leftovers(d):
    """TASKS #528: the processes still running whose command line names the case's directory d — this run and its
    ancestors excepted (the make recipe's scratch_lock.py names the work dir) — killed here, returned
    as "pid argv" strings. The sandbox harnesses start their daemons through sandbox/sbx_reap.py (they die with the
    harness), so after a case returns this must be empty; a non-empty list is a LEAK the run reports."""
    found, mine = [], set()
    pid = os.getpid()
    while pid > 1 and pid not in mine:                   # this run and its ancestors (scratch_lock.py names the work dir)
        mine.add(pid)
        try:
            pid = int(open("/proc/%d/stat" % pid).read().rsplit(")", 1)[1].split()[1])
        except (OSError, ValueError, IndexError):
            break
    for pid in os.listdir("/proc"):
        if not pid.isdigit() or int(pid) in mine:
            continue
        try:
            argv = open("/proc/%s/cmdline" % pid, "rb").read().split(b"\0")
        except OSError:
            continue
        # the directory itself or a path under it — never a sibling whose name merely starts with it (r626: mutant
        # eng_stall_always's scan killed eng_stall_always_unit's compiler: "BROKEN: MIPS build failed" with no output)
        if any(x == d.encode() or (d.encode() + b"/") in x for x in argv):
            try:
                os.kill(int(pid), 9)
            except OSError:
                continue
            found.append("%s %s" % (pid, b" ".join(argv).decode(errors="replace")[:160]))
    return found


def leak_probe(work):
    """the scanner's positive control: a process naming a marker dir must be found (and killed), nothing else"""
    mark = os.path.join(work, "leak_probe")
    p = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)", mark], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL)
    time.sleep(0.2)
    got = leftovers(mark)
    p.wait()
    return len(got) == 1 and got[0].startswith("%d " % p.pid) and not leftovers(mark)


def main():
    ap = argparse.ArgumentParser()
    # --guard-cc / --guard-lib (W892): the guardian's static sandbox build (ngd_guard.c + ngd_drv.c + the pure tier), one per
    # mutant beside its omci_ngd.sbx — the sandboxes link it at <tree>/usr/sbin/omng (events_sbx.py guard_bin)
    for k in ("src", "work", "mips-cc", "mips-lib", "host-cc", "host-lib", "stock2", "top", "guard-cc", "guard-lib"):
        ap.add_argument("--" + k, required=True)
    ap.add_argument("--only", default="")
    # W1144: the image's gpon packages (the init kind's NGD_STOP_BEFORE scripts) — tool.mk passes $(BIG)'s: a git worktree has no
    # openwrt-build/ beside its omci-utils-ng, so <top>/../openwrt-build (the default) made every run's init CONTROL BROKEN there
    ap.add_argument("--gpon-pkg", default="")
    a = ap.parse_args()
    work = os.path.realpath(a.work)
    if not work.startswith("/") or work.count("/") < 3 or ".." in a.work:
        print("mutate: BROKEN: --work must be an absolute path with >= 3 components"); return 2
    os.makedirs(work, exist_ok=True)
    if not leak_probe(work):                             # TASKS #528: the leftover scan must be able to see a process
        print("mutate: BROKEN: leak_probe — the leftover-process scan did not find its positive control"); return 2

    def build(name, mut):
        d = os.path.join(work, name)
        if os.path.isdir(d):
            assert os.path.realpath(d).startswith(work + "/")
            shutil.rmtree(d)
        srcd = os.path.join(d, "src")
        shutil.copytree(a.src, srcd, ignore=shutil.ignore_patterns("*.o"))
        if mut:
            _, f, needle, repl, kind, _, _ = mut
            p = os.path.join(srcd, f)
            t = open(p).read()
            if t.count(needle) != 1:
                raise Broken("mutate: BROKEN: needle for %s found %d times in %s" % (name, t.count(needle), f))
            open(p, "w").write(t.replace(needle, repl))
        sbx = os.path.join(d, "omci_ngd.sbx")
        # the tool.mk flags carry -Isrc/omci_ngd (the ORIGINAL tree): point it at the mutant copy, so a mutated
        # HEADER is what every file (test/*.c included) sees
        mips_cc = a.mips_cc.replace("-Isrc/omci_ngd", "-I" + srcd)
        host_cc = a.host_cc.replace("-Isrc/omci_ngd", "-I" + srcd)
        if "-I" + srcd not in mips_cc or "-I" + srcd not in host_cc:
            raise Broken("mutate: BROKEN: -Isrc/omci_ngd not found in the compiler flags")
        trace = os.path.join(a.top, "src/trace/trace_dec.c")   # TASKS #701: ngd_drop.c names OMCI actions with it (OMNG_SHARED)
        rc, out = sh('%s -o %s %s/omci_ngd.c %s/ngd_pure.c %s/ngd_ev.c %s/ngd_drv.c %s/ngd_live.c %s/ngd_shaper.c '
                     '%s/ngd_live_sys.c %s/ngd_ubus.c %s/ngd_api.c %s/ngd_mod.c %s/ngd_drop.c %s %s'
                     % (mips_cc, sbx, srcd, srcd, srcd, srcd, srcd, srcd, srcd, srcd, srcd, srcd, srcd, trace, a.mips_lib),
                     a.top)   # TASKS #632 N2.7: + ngd_ubus.c, the dynamic link (mips_cc carries -isystem staging + LDDYN);
                              # W933 (TASKS #657 C6): + ngd_mod.c, the module host (the sandbox build hosts no module)
        if rc:
            raise Broken("mutate: BROKEN: MIPS build of %s failed\n%s" % (name, out[-1500:]))
        guard = os.path.join(d, "ngd_guard.sbx")         # W892: the guardian, from THIS copy (events_sbx.py takes it beside sbx)
        gcc = a.guard_cc.replace("-Isrc/omci_ngd", "-I" + srcd)
        if "-I" + srcd not in gcc:
            raise Broken("mutate: BROKEN: -Isrc/omci_ngd not found in the guardian's compiler flags")
        rc, out = sh('%s -o %s %s/ngd_guard.c %s/ngd_drv.c %s/ngd_pure.c %s/ngd_ev.c %s/ngd_live.c %s/ngd_shaper.c %s/ngd_api.c %s'
                     % (gcc, guard, srcd, srcd, srcd, srcd, srcd, srcd, srcd, a.guard_lib), a.top)
        if rc:
            raise Broken("mutate: BROKEN: MIPS guardian build of %s failed\n%s" % (name, out[-1500:]))
        unit = os.path.join(d, "ngd_ev_test")
        rc, out = sh('%s -o %s %s/test/ngd_ev_test.c %s/ngd_pure.c %s/ngd_ev.c %s'
                     % (host_cc, unit, srcd, srcd, srcd, a.host_lib), a.top)
        if rc:
            raise Broken("mutate: BROKEN: host unit build of %s failed\n%s" % (name, out[-1500:]))
        ngdu = os.path.join(d, "ngd_test")
        rc, out = sh('%s -o %s %s/test/ngd_test.c %s/ngd_pure.c %s/ngd_ev.c %s/ngd_api.c %s'
                     % (host_cc, ngdu, srcd, srcd, srcd, srcd, a.host_lib), a.top)
        if rc:
            raise Broken("mutate: BROKEN: host ngd_test build of %s failed\n%s" % (name, out[-1500:]))
        lunit = os.path.join(d, "ngd_live_test")
        rc, out = sh('%s -DNGD_LIVE_PUSH_PROBE=ngd_live_test_probe -o %s %s/test/ngd_live_test.c %s/ngd_live.c %s/ngd_shaper.c %s'
                     % (host_cc, lunit, srcd, srcd, srcd, a.host_lib), a.top)
        if rc:
            raise Broken("mutate: BROKEN: host ngd_live_test build of %s failed\n%s" % (name, out[-1500:]))
        dunit = os.path.join(d, "ngd_drop_test")         # TASKS #701 (W1097)
        rc, out = sh('%s -o %s %s/test/ngd_drop_test.c %s/ngd_pure.c %s/ngd_ev.c %s/ngd_live.c %s/ngd_shaper.c %s/ngd_api.c '
                     '%s/ngd_drop.c %s %s' % (host_cc, dunit, srcd, srcd, srcd, srcd, srcd, srcd, srcd, trace, a.host_lib), a.top)
        if rc:
            raise Broken("mutate: BROKEN: host ngd_drop_test build of %s failed\n%s" % (name, out[-1500:]))
        return d, srcd, sbx, None

    def run_kind(kind, d, srcd, sbx, parse, scen):
        if kind == "sbx":
            return sh('bash %s/sandbox/run.sh %s %s %s %s' % (srcd, d, sbx, srcd, scen), a.top)
        if kind == "unit":
            return sh(os.path.join(d, "ngd_ev_test"), a.top)
        if kind == "ngdunit":
            return sh(os.path.join(d, "ngd_test"), a.top)
        if kind == "events":
            ev = os.path.join(d, "events")
            assert os.path.realpath(ev).startswith(work + "/")
            if os.path.isdir(ev):
                shutil.rmtree(ev)
            os.makedirs(ev)
            return sh('python3 %s/sandbox/events_sbx.py --root %s --bin %s --scen %s' % (srcd, ev, sbx, scen), a.top)
        if kind == "live":
            lv = os.path.join(d, "live")
            assert os.path.realpath(lv).startswith(work + "/")
            if os.path.isdir(lv):
                shutil.rmtree(lv)
            os.makedirs(lv)
            return sh('python3 %s/sandbox/live_sbx.py --root %s --bin %s --scen %s' % (srcd, lv, sbx, scen), a.top)
        if kind == "liveunit":
            return sh(os.path.join(d, "ngd_live_test"), a.top)
        if kind == "dropunit":
            return sh(os.path.join(d, "ngd_drop_test"), a.top)
        if kind == "livegold":
            return sh('python3 %s/test/live_check.py golden --unit %s/ngd_live_test --work %s/gold' % (srcd, d, d), a.top)
        if kind == "init":
            omcid = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(a.stock2))), "etc/init.d/omcid.sh")
            # W1038: the inits whose K link follows this one's (tool.mk NGD_STOP_BEFORE)
            gpon = a.gpon_pkg or os.path.join(os.path.dirname(os.path.abspath(a.top)), "openwrt-build/openwrt/package/gpon")
            before = "".join(" --stop-before %s" % os.path.join(gpon, x) for x in (
                "gpon-stack-config/files/etc/init.d/config_onu", "gpon-pon-watch/files/pon_watch.init"))
            return sh('sh %s/test/init_test.sh %s %s/files/omci_ngd.init%s %s' % (srcd, d, srcd, before, omcid), a.top)
        raise Broken("mutate: BROKEN: run kind %r unknown" % kind)

    muts = [m for m in MUTANTS if not a.only or m[0] in a.only.split(",")]
    ts = slots()
    pmap = (lambda fn, items: ts.pmap(fn, items, rss_mb=400, label="ngd_mut")) if ts else (lambda fn, items: [fn(x) for x in items])
    # CONTROL: unmutated copy, every scenario set and unit test the mutants use
    try:
        d, srcd, sbx, parse = build("control", None)
    except Broken as e:
        print(e); return 2
    scen = ",".join(sorted({s for m in muts if m[4] == "sbx" for s in m[5].split(",")}))
    evscen = ",".join(sorted({s for m in muts if m[4] == "events" for s in m[5].split(",")}))
    lvscen = ",".join(sorted({s for m in muts if m[4] == "live" for s in m[5].split(",")}))
    runs = [("sbx", scen), ("init", None), ("unit", None), ("ngdunit", None), ("liveunit", None), ("dropunit", None),
            ("livegold", None)] + ([("events", evscen)] if evscen else []) + ([("live", lvscen)] if lvscen else [])
    runs = [(kind, sc) for kind, sc in runs if not (kind == "sbx" and not sc)]

    def one(m):
        name, kind, sc, want = m[0], m[4], m[5], m[6]
        try:
            d, srcd, sbx, parse = build(name, m)
        except Broken as e:
            return None, str(e)
        rc, out = run_kind(kind, d, srcd, sbx, parse, sc)
        left = leftovers(d)
        if left:
            return False, "LEAK     mutant %-22s left %d process(es) running after its case (TASKS #528): %s" % (
                name, len(left), "; ".join(left))
        if kind in ("sbx", "events", "live"):
            failed = set(re.findall(r"^FAIL (\S+)", out, re.M))
            hit = all(w in failed for w in want)
            starved = set(re.findall(r"^BRKN (\S+)", out, re.M)) & set(want)
            if starved and not hit:                      # W837: the host left the row unmeasured — neither caught nor survived
                return "starved", "STARVED mutant %-22s rc %d: %s BROKEN PROBE (host starved) — not a verdict" % (
                    name, rc, sorted(starved))
        elif kind in ("unit", "ngdunit", "liveunit", "dropunit"):
            failed = set(re.findall(r"^FAIL (.+)$", out, re.M))
            hit = all(w in failed for w in want)
        elif kind == "livegold":
            failed = set(re.findall(r"^FAIL (\S+)", out, re.M))
            hit = all(w in failed for w in want)
        else:
            hit = all(w in out for w in want)
        caught = rc == 1 and hit
        return caught, "%s mutant %-22s rc %d, needs %s -> %s" % ("ok  " if caught else "SURVIVED", name, rc, want,
                                                                ("caught" if caught else "NOT caught: " + out[-800:]))

    # TASKS #512: the control's runs (each its own dir under control/) and every mutant (its own <work>/<name>) are
    # independent: ONE list in the shared pool (tools/test_slots.py), the longest first (EST), the mutants speculatively
    # alongside the control. Everything is printed afterwards in the serial order: a failing control run is reported as
    # before and no mutant line is printed (the serial loop never reached them); the first BROKEN mutant ends the output.
    items = [("control", r) for r in runs] + [("mutant", m) for m in muts]

    def cost(it):
        kind, sc = (it[1][0], it[1][1]) if it[0] == "control" else (it[1][4], it[1][5])
        if it[0] == "control" and kind == "sbx":
            return 1000                                  # every scenario the mutants use, one after another
        return max([EST.get("%s:%s" % (kind, s), 0) for s in (sc or "").split(",")] + [EST.get(kind, 3)])

    perm = sorted(range(len(items)), key=lambda i: (-cost(items[i]), i))
    got = pmap(lambda it: run_kind(it[1][0], d, srcd, sbx, parse, it[1][1]) if it[0] == "control" else one(it[1]),
               [items[i] for i in perm])
    res = [None] * len(items)
    for i, r in zip(perm, got):
        res[i] = r
    for (kind, sc), (rc, out) in zip(runs, res[:len(runs)]):
        if rc == 75:                                     # W837: host_starve.RC_STARVED — no row failed, a timing row unmeasured
            print("mutate: BROKEN PROBE: the CONTROL (unmutated) %s run was host-starved (rc 75)\n%s" % (kind, out[-2000:])); return 75
        if rc != 0:
            print("mutate: BROKEN: the CONTROL (unmutated) %s run failed rc %d\n%s" % (kind, rc, out[-2000:])); return 2
    print("mutate: control passes (sbx %s + init + unit + ngdunit + liveunit + dropunit + livegold + events %s + live %s)"
          % (scen, evscen, lvscen))

    survived = starved = 0
    for caught, line in res[len(runs):]:
        print(line)
        if caught is None:
            return 2
        if caught == "starved":
            starved += 1
            continue
        survived += not caught
    print("mutate: %d mutants, %d caught, %d survived%s" % (len(muts), len(muts) - survived - starved, survived,
                                                         ", %d host-starved (BROKEN PROBE)" % starved if starved else ""))
    left = leftovers(work)                               # TASKS #528: the control's runs too — nothing may outlive the run
    if left:
        print("mutate: LEAK: %d process(es) still running under %s after the run (killed): %s" % (len(left), work, "; ".join(left)))
        return 1
    return 1 if survived else (75 if starved else 0)


# seconds per run, measured 2026-10-01 one scenario per process ("kind:scenario", or the kind): ORDER only (sbx_par.py's
# idea: the long ones start first, so the last one to finish is not a long one started late)
EST = {"live:lv_latency": 64, "live:lv_tcg": 75, "sbx:reconnect": 45, "live:lv_events_watched": 16, "events:ev_lazy": 24, "events:ev_slow_wake": 12, "live:lv_basic": 40, "live:lv_restart": 16, "events:ev_throttle": 14,
       "sbx:main": 30, "sbx:json": 30, "sbx:restart": 12, "events:ev_missing": 9, "events:ev_stall": 8, "events:ev_blocked": 12, "events:ev_guard_fail": 16,
       "events:ev_enable_fail": 8, "events:ev_guard_life": 8, "events:ev_ovf_cap": 7, "sbx:missing": 7, "live:lv_cli": 6,
       "events:ev_burst": 2, "events:ev_guard_race": 12, "events:ev_api": 25, "live:lv_api": 55, "events:ev_drops": 45}


def slots():
    """tools/test_slots.py (the machine-wide pool), next to this tree or under the cwd (= --top); None: serial"""
    for d in (os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"), os.path.join(os.getcwd(), "tools")):
        if os.path.isfile(os.path.join(d, "test_slots.py")):
            sys.path.insert(0, os.path.realpath(d))
            import test_slots
            return test_slots
    return None

sys.exit(main())
