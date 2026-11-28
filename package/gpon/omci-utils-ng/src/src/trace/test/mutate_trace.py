#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mutate_trace.py — the OMCI recording (TASKS #486 P1) is load-bearing: each mutant removes or bends ONE behaviour of the
writer, the credential rule and its marks (TASKS #521), the reader, the decoder, the CLI, omcid's record points or omci_ngd's side,
and a NAMED assertion must fail. The recording is OUR omcid's own log (format 3, TASKS #632 N2.6) — its writer and snapshot
protocol (src/common/omci_log.h), omcid's record points and setting (omcid_sys_log.c, omcid_sys_hook.c) and the reader (kinds
unit / hook / equiv / cli). TASKS #632 step 3 (W830): the credential rule is src/common/omci_cred.h; omio_entry.c's OMIO_POL
arm is omcid_sys_hook.c. W1352: the version-2 ring (its test writer, its reader) is gone — its mutants are re-aimed at omcid's
log or RETIRED with a verdict (RETIRED below). TEST ONLY.

    mutate_trace.py --top <omci-utils-ng> --work <abs dir ending in /build/scratch/trace_mut> --make-vars "<VAR=val ...>"
                    [--only name,name]

For each mutant: a COPY of the tree (src, lib, tools, tests, smoke, Makefile, and build/{mips,host,.flagsig} with their
mtimes, so only what the mutant touches is rebuilt) under <work>/<name>/omci-utils-ng; each (file, needle, replacement)
applied — a needle must occur exactly once, else BROKEN; the kind's commands run in the copy; the mutant is CAUGHT only if a
command fails AND the named assertion is in the output. A CONTROL (the unmutated copy, every kind the mutants use) must pass
first — a clause that never failed is not evidence, and neither is one that fails without the mutant.
rc 0 every mutant caught · 1 a mutant survived · 2 broken probe. The only delete: <work>/<name>, after a realpath check.
"""
import argparse, os, shutil, subprocess, sys

H = "src/common/omci_cred.h"          # (TASKS #632 step 3: omio.h's credential rule)
E = "src/omcid/omcid_hook.c"          # (TASKS #632 step 3: omio_entry.c's OMIO_POL arm — OUR omcid's hook; its pure half since TASKS #658 F19)
D = "src/trace/trace_dec.c"
C = "src/trace/omci_trace.c"
N = "src/omci_ngd/omci_ngd.c"
P = "src/omci_ngd/ngd_pure.c"
L = "src/common/omci_log.h"
S = "src/omcid/omcid_sys_log.c"
R = "src/trace/rec_parse.c"
K = "src/common/omci_keep.h"          # TASKS #737 (W1157): the kept logs
# (name, [(file, needle, replacement)], kind, the assertion text that must appear among the failures)
MUTANTS = [
    # the credential rule (DESIGN §2.2; omio.h omio_trace_secret_map — the export reader's, D38: the writer marks nothing)
    ("redact_serial_kept", [(H, "const u32 secret = (1u << (16 - 3)) | (1u << (16 - 10)) | (1u << (16 - 11));",
                             "const u32 secret = (1u << (16 - 10)) | (1u << (16 - 11));")],
     "unit", "FAIL R1 [256 attr 3]"),
    ("redact_password_kept", [(H, "const u32 secret = (1u << (16 - 3)) | (1u << (16 - 10)) | (1u << (16 - 11));",
                               "const u32 secret = (1u << (16 - 3)) | (1u << (16 - 10));")],
     "unit", "FAIL R3 [256 attr 11]"),
    ("redact_upload_skipped", [(H, "f = omio_tr_values(b, map, (u32)b[8] << 8 | b[9], (u32)b[12] << 8 | b[13], 14u, end, 0, lim);",
                                "f = 0;")],
     "unit", "FAIL R6 [upload next of 256, attr 3]"),
    ("whole_148_missing", [(H, "cls == 65530u || cls == 148u || cls == 250u", "cls == 65530u || cls == 250u")],
     "unit", "FAIL R8 [148]"),
    # D38 (W815): the IP host config data (a MAC, addresses) is PERSONAL — made a credential again, a consented report loses it
    ("personal_134_credential_again", [(H, "\treturn cls == 65530u || cls == 148u ||", "\treturn cls == 134u || cls == 65530u || cls == 148u ||")],
     "unit", "FAIL R8b [134, 157, 347]"),
    # W681 (#526 Z12-03, D12): ZTE's credentials
    ("whole_250_missing", [(H, "cls == 148u || cls == 250u || cls == 65296u ||", "cls == 148u || cls == 65296u ||")],
     "unit", "FAIL R8 [250]"),
    ("whole_65296_missing", [(H, "cls == 250u || cls == 65296u ||", "cls == 250u ||")],
     "unit", "FAIL R8 [65296]"),
    ("whole_65317_missing", [(H, " || cls == 65317u;", ";")],
     "unit", "FAIL R8 [65317]"),
    ("zte_247_not_walked", [(H, "\tcase 247u: *sec_out = secret247;", "\tcase 0x10000u: *sec_out = secret247;")],
     "unit", "FAIL R15 [247 attr 10]"),
    ("zte_247_password_kept", [(H, "const u32 secret247 = (1u << (16 - 10));", "const u32 secret247 = 0;")],
     "unit", "FAIL R15 [247 attr 10]"),
    ("zte_247_short_attr3", [(H, "ont3_g_size[16] = { 1, 1, 14, 4,", "ont3_g_size[16] = { 1, 1, 8, 4,")],
     "unit", "FAIL R15 [247 attr 10]"),
    # W813 (D12): the circuit pack's serial number (ME 6 attribute 3 = the GTC serial), and the walk held to the per-attribute rule
    ("cpack_serial_kept", [(H, "const u32 secret6 = (1u << (16 - 3));", "const u32 secret6 = 0;")],
     "unit", "FAIL R16 [6 attr 3]"),
    ("cpack_not_walked", [(H, "\tcase 6u: *sec_out = secret6;", "\tcase 0x10001u: *sec_out = secret6;")],
     "unit", "FAIL R16b [upload next of 6, attr 3]"),
    ("cpack_serial_short", [(H, "cpack_size[14] = { 1, 1, 8, 14,", "cpack_size[14] = { 1, 1, 4, 14,")],
     "unit", "FAIL R16 [6 attr 3]"),          # R17 takes its sizes from the same table: a wrong SIZE is R16's to see
    ("walk_disagrees_with_rule", [(H, "return (((sec | ~known) & 0xffffu) >> (16u - a)) & 1u;",
                                   "return ((((sec | ~known) & 0xffffu) >> (16u - a)) & 1u) || (cls == 6u && a == 9u);")],
     "unit", "FAIL R17 the rule's walk marks exactly"),
    ("crc_kept", [(H, "\tif (f && !ext) omio_tr_mark(map, 44u, OMIO_TRACE_MSG, lim);", "\t(void)0;")],
     "unit", "FAIL R1 [256 attr 3]"),
    ("padding_kept", [(H, "\t\tomio_tr_mark(map, off, end, lim);\n\t\treturn f | (z != 0);", "\t\treturn f | (z != 0);")],
     "unit", "FAIL R4b [256]"),
    ("ext_onu_g_walked", [(H, "\tif (ext) return omio_tr_mark(map, vstart, end, lim);", "\tif (0) return omio_tr_mark(map, vstart, end, lim);")],
     "unit", "FAIL R10b extended ONU-G"),
    ("foreign_dev_kept", [(H, "\tif (b[3] != OMIO_DEV_BASE && b[3] != OMIO_DEV_EXT) return omio_tr_mark(map, 8, lim, lim);",
                           "\tif (b[3] != OMIO_DEV_BASE && b[3] != OMIO_DEV_EXT) return 0;")],
     "unit", "FAIL R10e"),
    # the marks (the log keeps the real bytes; D38, W815: the export reader marks and masks)
    ("writer_drops_credential_class", [(L, "\tif (!__atomic_load_n(&h->enabled, __ATOMIC_RELAXED) || !m || !seq)\n\t\treturn 0;",
                                        "\tif (!__atomic_load_n(&h->enabled, __ATOMIC_RELAXED) || !m || !seq ||\n"
                                        "\t    (len >= 6u && m[4] == 1u && m[5] == 0u))\n\t\treturn 0;")],
     "unit", "FAIL R0 every message of the rule's table is recorded with its REAL bytes"),
    ("reader_mask_no_op", [(D, "\t\tif (r->smap[i]) r->msg[i] = 0;", "\t\t(void)0;")],
     "unit", "FAIL R13 the reader's marks = the export's rule"),
    ("text_attr_tag_lost", [(D, "\tif (secret) sb_puts(sb, TRC_SECRET_TAG);      /* the LAST thing on the line", "\tif (0) sb_puts(sb, TRC_SECRET_TAG);      /* the LAST thing on the line")],
     "unit", "FAIL decode: text — every line holding a credential ends with"),
    ("raw_tag_lost", [(D, "the whole message (48 bytes at least, zero past len) */\n\tif (r->secret) sb_puts(sb, TRC_SECRET_TAG);",
                       "the whole message (48 bytes at least, zero past len) */\n\tif (0) sb_puts(sb, TRC_SECRET_TAG);")],
     "unit", "FAIL decode: raw"),
    ("json_attr_not_secret", [(D, "\tsb_puts(sb, \",\\\"secret\\\":\");\n\tomng_json_bool(sb, secret);\n\tsb_puts(sb, \",\\\"value\\\":\");",
                               "\tsb_puts(sb, \",\\\"secret\\\":\");\n\tomng_json_bool(sb, false);\n\tsb_puts(sb, \",\\\"value\\\":\");")],
     "cli", "FAIL canary.json_kept_and_marked"),
    ("secret_mask_wrong", [(D, "sb_puts(sb, r->smap[i] ? \"ff\" : \"00\");", "sb_puts(sb, \"00\");")],
     "cli", "FAIL canary.json_kept_and_marked"),
    # D38 (W815): the pre-W815 default — a pcap masked inside the unit — must fail
    ("pcap_masked_by_default_again", [(C, "\t(void)no_mask;                                       /* D38 (W815): a pcap is no longer masked by default */",
                                       "\tif (pcap && !no_mask) mask = true;")],
     "cli", "FAIL canary.pcap_default_holds_them"),
    ("cli_mask_ignored", [(C, "\tif (mask) trc_mask(&rec);\n", "")],
     "cli", "FAIL canary.none_in_masked_outputs"),
    # the writer
    # the reader
    # (TASKS #632 N2.6: omci_trace's own selection, both formats — trc_select)
    ("select_since_off_by_one", [(D, "\t\tif (since >= s->w1) start = s->w1;\n\t\telse if (since > start) start = since;",
                                  "\t\tif (since >= s->w1) start = s->w1;\n\t\telse if (since > start) start = since + 1u;")],
     "unit", "FAIL L12 reader: --since / --last select by seq"),
    # the decoder / the CLI
    ("decode_171_inner_vid", [(D, "x->ti_v = (w4 >> 3) & 0x1fffu;", "x->ti_v = (w4 >> 4) & 0x1fffu;")],
     "unit", "FAIL decode: ME 171 row fields (json)"),
    ("pcap_ethertype", [(D, "\tset_be16(out + 28, TRC_ETHERTYPE);", "\tset_be16(out + 28, 0x0800u);")],
     "unit", "FAIL pcap: header, upstream MACs"),
    ("text_result_name_lost", [(D, "\t\tif (rn) sb_printf(sb, \" (%s)\", rn);", "\t\t(void)rn;")],
     "cli", "FAIL golden.text"),
    ("cli_missing_ring_rc0", [(C, "(is omcid running?)\\n\", path, strerror(-fd));\n\t\treturn 2;",
                               "(is omcid running?)\\n\", path, strerror(-fd));\n\t\treturn 0;")],
     "cli", "FAIL exit.missing_is_2"),
    # W855: a failed write says so; --help is the usage on stdout
    ("cli_write_fail_silent", [(C, "\tif (!said)\n\t\tdprintf(2, \"omci_trace: cannot write", "\tif (!said && 0)\n\t\tdprintf(2, \"omci_trace: cannot write")],
     "cli", "FAIL exit.pcap_write_fails_is_3_said"),
    ("cli_help_is_usage_error", [(C, "\t\t\tio_write_str(1, USAGE_TEXT);\n\t\t\treturn 0;", "\t\t\treturn usage();")],
     "cli", "FAIL exit.help_--help_is_0"),
    # omci_ngd
    ("ngd_record_default_off", [(P, "\tif (!ngd_uci_val(buf, len, \"omci_record\", b, sizeof b)) return 1u;",
                                 "\tif (!ngd_uci_val(buf, len, \"omci_record\", b, sizeof b)) return 0u;")],
     "ngd", "FAIL omci_record: absent/1/yes/empty = record"),
    ("ngd_json_records_zero", [(P, "\tjkey_u(sb, \"records\", in->trace_records, true);", "\tjkey_u(sb, \"records\", 0, true);")],
     "ngd", "FAIL json: trace section of a log"),   # (the check's name since TASKS #632 N2.6)
    # TASKS #632 N2.6: OUR omcid's log — the writer and the snapshot protocol (omci_log.h; trace_test L1-L12)
    ("log_no_release", [(L, "\t\t__atomic_store_n(&h->tpos, t, __ATOMIC_RELAXED);\n", "")],
     "unit", "FAIL L5 log: snapshot after the laps"),
    ("log_no_pad", [(L, "\t\t\tr->seq = 0;\n\t\t\tr->size = (u16)(pad > 0xfffcu ? 0xfffcu : pad);", "\t\t\t(void)r;")],
     "unit", "FAIL L5 log: after laps"),
    ("log_enabled_ignored", [(L, "if (!__atomic_load_n(&h->enabled, __ATOMIC_RELAXED) || !m || !seq)", "if (!m || !seq)")],
     "unit", "FAIL L4 log: enabled 0 writes nothing"),
    ("log_before_lost", [(L, "\tif (blen) memcpy(data + off + OLOG_REC_HDR + len, b, blen);\n", "")],
     "unit", "FAIL L2/L3 log:"),
    ("log_snapshot_no_recheck", [(L, "\tt2 = __atomic_load_n(&h->tpos, __ATOMIC_ACQUIRE);", "\tt2 = t1;")],
     "unit", "FAIL L6 log: records the writer released during the copy"),
    ("log_walk_trusts_size", [(L, "\t\tif (olog_align4(OLOG_REC_HDR + (u32)r.len + r.blen) != r.size || r.len > OLOG_MSG_MAX || r.blen > OLOG_MSG_MAX)\n\t\t\treturn -1;",
                                "\t\tif (r.len > OLOG_MSG_MAX || r.blen > OLOG_MSG_MAX)\n\t\t\treturn -1;")],
     "unit", "FAIL L13 log: the walk stops at a record whose size disagrees"),
    # the reader's format-3 path (trace_dec.c)
    # (cut coherently — n, the copy and the zero fill together: n alone would underflow the fill and crash, not assert)
    ("reader_v3_cut_48", [(D, "\tr->n = e.len > OMIO_TRACE_MSG ? e.len : OMIO_TRACE_MSG;\n\tmemcpy(r->msg, e.msg, e.len);\n"
                              "\tmemset(r->msg + e.len, 0, r->n - e.len);",
                           "\tr->n = OMIO_TRACE_MSG;\n\tmemcpy(r->msg, e.msg, e.len < OMIO_TRACE_MSG ? e.len : OMIO_TRACE_MSG);\n"
                           "\tif (e.len < OMIO_TRACE_MSG) memset(r->msg + e.len, 0, OMIO_TRACE_MSG - e.len);")],
     "unit", "FAIL L11 reader: an extended ONU-G message of 100 bytes"),
    ("reader_v3_json_extras_lost", [(D, "\t{                                                 /* TASKS #632 N2.6: omcid's log",
                                     "\tif (0) {                                         /* TASKS #632 N2.6: omcid's log")],
     "cli", "FAIL v3.golden.json"),
    # OUR omcid's record points (omio_entry.c, OMIO_POL) and its writer (omcid_sys_log.c); hook_test
    ("omcid_down_not_recorded", [(E, "\trec_recv(ex.p_data, ex.length);                     /* TASKS #632 N2.6: into the owner's log */", "\t(void)rec_recv;")],
     "hook", "FAIL rx.recorded"),
    ("omcid_ext_flag_lost", [(S, "\t\tflags |= OLOG_F_EXT;\n", "")],
     "hook", "FAIL rx_ext.recorded_whole_with_ext"),
    ("omcid_failed_send_recorded", [(E, "\t\tif (rc >= 0)\n\t\t\trec_send(ex.p_data, ex.length);",
                                     "\t\trec_send(ex.p_data, ex.length);")],
     "hook", "FAIL tx_fail.not_recorded"),
    # W714 P1 (r626): --assist = diagnose.uc trace_norm's rule in C; the differential test (src/assist/test/trace_equiv.py)
    # must catch every bend of it
    ("assist_busy_kept", [(D, "(!x.has_res || x.res == 0u || x.res == 6u));", "(!x.has_res || x.res == 0u));")],
     "assist", "FAIL trace_equiv"),
    ("assist_uni_create_171", [(D, "x->uni_create = x->ty == OMIO_ACT_CREATE && (x->cls == 47u || x->cls == 171u);",
                                "x->uni_create = x->ty == OMIO_ACT_CREATE && x->cls == 47u;")],
     "assist", "FAIL trace_equiv"),
    ("assist_up_answers_all", [(D, "\treturn !(x.up && !x.uni_create &&", "\treturn !(0 && !x.uni_create &&")],
     "assist", "FAIL trace_equiv"),
    ("assist_ident_upload_inst", [(D, "{ icls = x.L.cls; inst = x.L.inst; }", "{ icls = x.L.cls; inst = get_be16(r->msg + 6); }")],
     "assist", "FAIL trace_equiv"),
    # W771 (#526 FX1, IOP 0x02): the Alloc-ID of a downstream T-CONT Set is kept (the assistant's qos.alloc_released reads it)
    ("assist_tcont_set_attrs", [(D, "if (!x.up && (x.uni_create || x.tcont_set || x.set171)) walk",
                                 "if (!x.up && (x.uni_create || x.set171)) walk")],   # re-aimed W813 (4b317e33 added set171)
     "assist", "FAIL trace_equiv"),
    ("assist_ident_257", [(D, "(cls == 257u || cls == 7u) ? (1u << 1) : 0u;", "cls == 7u ? (1u << 1) : 0u;")],
     "assist", "FAIL trace_equiv"),
    ("assist_ident_failed_read", [(D, "(x.has_res && x.res != 0u))\n\t\treturn false;", "0)\n\t\treturn false;")],
     "assist", "FAIL trace_equiv"),
    ("assist_count_short", [(C, "\t\t\tused += rec.len >= 8u;", "\t\t\tused++;")],
     "assist", "FAIL trace_equiv"),
    ("assist_held_written", [(C, "u32 held = inf.held, used = 0;", "u32 held = inf.head, used = 0;")],
     "assist", "FAIL trace_equiv"),
    ("assist_off_ignored", [(C, "\t\tif (!inf.enabled) {\n\t\t\tsb_printf(&sb, \"{\\\"assist\\\":1,\\\"available\\\":false",
                             "\t\tif (0) {\n\t\t\tsb_printf(&sb, \"{\\\"assist\\\":1,\\\"available\\\":false")],
     "assist", "FAIL trace_equiv"),    # W996 (W991 G13): a Create request's set-by-create body — decoded, laid out by omcid's set-by-create table, read back by
    # the recording parser, and masked by the credential rule like a Set
    ("create_no_body", [(D, "\t} else if (L->ar && !L->ak && L->action == OMIO_ACT_CREATE) {", "\t} else if (0) {")],
     "unit", "FAIL create: ME 45"),
    ("create_set_layout", [(D, "\tif (L->create) tab = trc_sbc_table(L->cls, &na, &mask);",
                            "\tif (L->create) { tab = trc_attr_table(L->cls, &na); mask = 0xffff; }")],
     "unit", "FAIL create: ME 47"),
    ("create_credential_unmarked", [(H, "\t\t\tmask = 0x10000u; vstart = c0;\n\t\t} else if (kind == OMIO_MT_AK && act == 26u) {",
                                     "\t\t\tmask = 0; vstart = end;\n\t\t} else if (kind == OMIO_MT_AK && act == 26u) {")],
     "unit", "FAIL create: ME 148"),
    ("create_not_parsed", [(R, "\t\tt->values = t->create; t->mask = sm;", "\t\tt->values = false; t->mask = sm;")],
     "unit", "FAIL: text Create class"),
    # TASKS #737 (W1157): the KEPT logs omcid writes beside its log (src/common/omci_keep.h) — each rule load-bearing
    ("keep_no_preroll", [(K, "\t\t\t\tokeep_preroll(k, main, seq, sec);\n", "")],
     "unit", "FAIL K2 keep"),
    ("keep_preroll_unbounded_time", [(K, " || (u32)(sec - r->sec) > OLOG_KEEP_QUIET_S)", ")")],
     "unit", "FAIL K2 keep"),
    ("keep_reset_inside_new_pin", [(K, "\t\tif (k->open && ((const struct olog_hdr *)k->map[k->open - 1u])->not_kept) okeep_end(k, OLOG_END_FULL);",
                                    "\t\tokeep_end(k, OLOG_END_FULL);")],
     "unit", "FAIL K3+K4 keep"),
    ("keep_quiet_never", [(K, "if ((u32)(sec - k->last_down_s) >= OLOG_KEEP_QUIET_S) okeep_end(k, OLOG_END_QUIET);",
                           "if (0) okeep_end(k, OLOG_END_QUIET);")],
     "unit", "FAIL K5 keep"),
    ("keep_latest_replaces_first", [(K, "u32 which = k->map[OKEEP_FIRST] ? OKEEP_LATEST : OKEEP_FIRST;", "u32 which = OKEEP_FIRST;")],
     "unit", "FAIL K6 keep"),
    ("keep_refused_not_distinct", [(K, "\tif (okeep_seen(h, okeep_msg(r), r->len, !a, res)) return;", "\t(void)okeep_seen; (void)res;")],
     "unit", "FAIL K7 keep"),
    ("keep_refused_answer_lost", [(K, "\tif (a)\n\t\t(void)olog_put(h, OMIO_DIR_UP,", "\tif (0)\n\t\t(void)olog_put(h, OMIO_DIR_UP,")],
     "unit", "FAIL K7 keep"),
    ("keep_success_refused", [(K, "\t\tif (res > 0) okeep_refused(", "\t\tif (res >= 0) okeep_refused(")],
     "unit", "FAIL K8 keep"),
    ("keep_unanswered_never", [(K, "if (q->seq && (q->tci == tci || k->ages + 1u - q->age >= OKEEP_PEND))", "if (0)")],
     "unit", "FAIL K9+K10 keep"),
    ("keep_internal_matched", [(K, "dir == OMIO_DIR_UP && !(flags & OLOG_F_INTERNAL) &&", "dir == OMIO_DIR_UP &&")],
     "unit", "FAIL K11 keep"),
    ("keep_cap_never", [(K, "else if ((u32)(sec - h->opened_s) >= OLOG_KEEP_CAP_S) okeep_end(k, OLOG_END_CAP);", "")],
     "unit", "FAIL K12 keep"),
    ("keep_full_wraps", [(K, "\tif (h->not_kept || !olog_room(h, len)) {", "\tif (0) {")],
     "unit", "FAIL K13 keep"),
    ("keep_attach_closed", [(K, "\tk->open = lo ? OKEEP_LATEST + 1u : fo ? OKEEP_FIRST + 1u : 0u;", "\tk->open = 0;")],
     "unit", "FAIL K14 keep"),
    ("keep_gap_ignored", [(K, "\t\telse if (h->head && seq != h->head + 1u) okeep_end(k, OLOG_END_GAP);", ""),
                          (K, "\tif (h->head && seq != h->head + 1u) { okeep_end(k, OLOG_END_GAP); return; }", "")],
     "unit", "FAIL K15 keep"),
    ("keep_fresh_writes_all", [(L, "\tmemset(map, 0, OLOG_HDR_BYTES);\n\th->magic = OLOG_MAGIC;", "\tmemset(map, 0, bytes);\n\th->magic = OLOG_MAGIC;")],
     "unit", "FAIL K16 keep"),
    ("keep_kind_unread", [(D, "\t\tinf->kind = __atomic_load_n(&h->kind, __ATOMIC_ACQUIRE);", "\t\tinf->kind = 0;")],
     "unit", "FAIL K17 reader: a kept log"),
    ("keep_hex_line_lost", [(C, "\t\t\tif (hex) trc_hex(&sb, &rec);\n", "")],
     "cli", "FAIL keep.refused_hex_has_test_select"),
    ("keep_noanswer_unsaid", [(D, "\tif (r->flags & OLOG_F_NOANSWER) sb_puts(sb, \" [no answer: omcid did not answer it]\");", "")],
     "cli", "FAIL keep.refused_noanswer"),
]

# mutants retired, each with its verdict (never dropped silently)
RETIRED = {
    "writer_marks_again": "W1352: its arm (the version-2 ring writer flagging OMIO_TRF_SECRET) is gone with the ring; omcid's log "
                          "reader drops the flag on read (trc_get) and marks by the rule alone (R13)",
    "reader_ignores_writer_flag": "W1352: the reader's fail-closed honouring of a writer's SECRET flag (format 2 before W815) is "
                                  "gone with the format; its check R14 went with it",
    "wrap_wrong_slot": "W1352: the version-2 ring writer is gone; the log's wrap is log_no_release / log_no_pad's (L5)",
    "enabled_ignored": "W1352: the version-2 ring writer is gone; the log's twin is log_enabled_ignored (L4)",
    "ext_flag_lost": "W1352: the version-2 ring writer is gone; omcid's log takes the EXT flag from omcid_sys_log.c",
    "trunc_flag_lost": "W1352: the version-2 ring writer's 48-byte cut is gone (the log keeps a message whole up to OLOG_MSG_MAX)",
    "reader_no_second_check": "W1352: the version-2 ring's slot protocol (trc_collect / trc_load's format-2 arm) is gone; the "
                              "log's snapshot recheck is log_snapshot_no_recheck (L6)",
    "reader_accepts_any_seq": "W1352: as reader_no_second_check",
    "reader_since_off_by_one": "W1352: trc_collect (the format-2 array reader) is gone; the selection's twin is "
                               "select_since_off_by_one (L12)",
    "changed_always": "TASKS #672 (W975): the policy stage that rewrote an answer (`chg &= RS_CHG`) is deleted — no writer sets "
                      "OMIO_TRF_CHANGED, and its killer (test-omcid-hook-equiv) went with it; W1008",
    "changed_never": "TASKS #672 (W975): as changed_always — the arm it bent is deleted; W1008",
    "omcid_before_dropped": "TASKS #672 (W975): the before-image is stored only for a CHANGED record, which no writer makes since "
                            "the policy stage left; its check (tx.before_image_is_omcids_answer) went with it; W1008",
    "omcid_before_after_the_rule": "TASKS #672 (W975): the rule (pol_tx) it reordered against is deleted; W1008",
    "omcid_record_setting_ignored": "TASKS #672 (W975): its arm moved from omcid_sys_pol.c (deleted) to omcid_main.c "
                                    "(record_apply), which only the REAL daemon runs — re-homed by W1011 as "
                                    "tools/omcid_exec_diff/fallback_mutants.py --set record (make test-omcid-record-mutants)",
    "failed_send_recorded": "TASKS #632 step 3 (W830): its arm (omio_entry.c's lib_hook.so send path, omio_sent) is deleted; "
                            "OUR omcid's twin is omcid_failed_send_recorded (equiv)",
    "down_not_recorded": "TASKS #632 step 3 (W830): its record point (omio.c omio_on_recv's tr_put into the format-2 ring) is "
                         "deleted; OUR omcid's twin is omcid_down_not_recorded (hook: rec_recv)",
    "ring_never_mapped": "TASKS #632 step 3 (W830): lib_hook.so's ring mapping (try_map_trace) is deleted — OUR omcid writes its "
                         "own log, created at its start (hook_test tx.log_created_by_omcid) and switched by the setting "
                         "(make test-omcid-record, W1011)",
}

KINDS = {
    "unit": ["make test-trace-unit"],
    "cli": ["make test-trace-cli"],
    "ngd": ["make test-omci_ngd-unit"],
    "hook": ["make test-omcid-hook"],
    "assist": ["make test-trace-assist"],
}


def sh(cmd, cwd, env, timeout=1500):
    p = subprocess.run(cmd, shell=True, cwd=cwd, env=env, capture_output=True, timeout=timeout)
    return p.returncode, (p.stdout + p.stderr).decode(errors="replace")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--top", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--make-vars", default="")
    ap.add_argument("--only", default="")
    a = ap.parse_args()
    top = os.path.realpath(a.top)
    work = os.path.realpath(a.work)
    if not work.endswith("/build/scratch/trace_mut") or ".." in a.work:
        print("mutate_trace: BROKEN: --work must end in /build/scratch/trace_mut"); return 2
    os.makedirs(work, exist_ok=True)
    muts = [m for m in MUTANTS if not a.only or m[0] in a.only.split(",")]
    if not muts:
        print("mutate_trace: BROKEN: no mutant selected"); return 2

    def copy(name, mut):
        d = os.path.join(work, name)
        if os.path.lexists(d):
            if os.path.islink(d) or not os.path.realpath(d).startswith(work + "/"):
                print("mutate_trace: BROKEN: refusing to remove %s" % d); sys.exit(2)
            shutil.rmtree(d)
        c = os.path.join(d, "omci-utils-ng")
        os.makedirs(c)
        for sub in ("src", "lib", "tools", "tests"):
            shutil.copytree(os.path.join(top, sub), os.path.join(c, sub), symlinks=True,
                            ignore=shutil.ignore_patterns("__pycache__"))
        shutil.copy2(os.path.join(top, "Makefile"), c)
        for sub in ("mips", "host"):                         # the current build, mtimes kept
            shutil.copytree(os.path.join(top, "build", sub), os.path.join(c, "build", sub), symlinks=True,
                            ignore=shutil.ignore_patterns("hub_*", "omio_mut", "trace_mut"))
        if os.path.exists(os.path.join(top, "build", ".flagsig")):   # else the Makefile wipes build/mips (flag signature)
            shutil.copy2(os.path.join(top, "build", ".flagsig"), os.path.join(c, "build", ".flagsig"))
        for f, needle, repl in (mut[1] if mut else []):
            p = os.path.join(c, f)
            t = open(p).read()
            if t.count(needle) != 1:
                print("mutate_trace: BROKEN: needle of %s found %d times in %s" % (name, t.count(needle), f)); sys.exit(2)
            open(p, "w").write(t.replace(needle, repl))
            os.utime(p)
        return c

    def run(c, kind):
        env = dict(os.environ, COPY=c, MAKEFLAGS="")
        out = ""
        for cmd in KINDS[kind]:
            rc, o = sh(cmd.replace("make ", "make %s " % a.make_vars, 1), c, env)
            out += o
            if rc:
                return rc, out
        return 0, out

    kinds = sorted({m[2] for m in muts})
    c = copy("control", None)
    for k in kinds:
        rc, out = run(c, k)
        if rc:
            print("mutate_trace: BROKEN: the CONTROL fails %s (rc %d)\n%s" % (k, rc, out[-2500:])); return 2
    shutil.rmtree(os.path.join(work, "control"))
    print("mutate_trace: control passes (%s)" % ", ".join(kinds))
    survived = 0
    for m in muts:
        c = copy(m[0], m)
        rc, out = run(c, m[2])
        caught = rc != 0 and m[3] in out
        if rc != 0 and not caught and ("error:" in out or "BROKEN" in out):
            print("mutate_trace: BROKEN: %s failed to build or probe\n%s" % (m[0], out[-2000:])); return 2
        print("mutate_trace: %-28s %-8s %s" % (m[0], "caught" if caught else "SURVIVED", m[3]))
        survived += not caught
        if caught:
            shutil.rmtree(os.path.join(work, m[0]))
    print("mutate_trace: %d mutants, %d caught, %d survived (%d retired: %s)" % (len(muts), len(muts) - survived, survived,
                                                                                 len(RETIRED), ", ".join(sorted(RETIRED))))
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
