#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""pf_mutate.py — every rule of `omng profile`'s PURE part is load-bearing (W1189 §4 X: test-profile-mutants): each MUTANT below
(one needle of src/profile replaced) must make its NAMED check of test/pf_test.c FAIL; the unmutated control must pass first.

    pf_mutate.py --top <omci-utils-ng> --work <dir> --host-cc "<cc + flags + includes>" --pure "<sources pf_test links>"
                 [--library build/personas.json --persona-dir src/presets/persona]
                 [--box-bm <build/mips> --rootfs <the image's root> [--make make] [--qemu-guard <host_guard.sh>]]

Each mutant: a copy of src/profile with ONE needle replaced (it must occur exactly once, else BROKEN PROBE); the host pf_test is
built from the copy and run; the check (an fnmatch pattern over its "FAIL pf:…" lines) must then fail. These are the PURE rules:
the scan, its notations, its refusal, the allow-list, the forced fields, the plan's projection of THE resolver's answer (W1432
§5: the rows with `same` false, a shape row among them — the applet compares nothing).
BOX_MUTANTS are the applet's SYS side (profile.c: where the needles come from), which only test/profile_test.py runs: the mips
omng is relinked from a COPY of --box-bm (mtimes kept, so make rebuilds the profile applet alone) with OMNG_SRC_profile pointed at
the mutated copy, and profile_test.py runs the named GROUP on it; a "FAIL <group>: <check>" line matching the pattern catches it.
Without --box-bm they are NOT RUN, said on their own line (rc 2: a mutant list half run measures nothing).
rc 0 every mutant caught · 1 a mutant survived / the control failed · 2 BROKEN PROBE (a box mutant not run included).
UNDER `make -n` / `-q` / `-t` IT DOES NOTHING (rc 0, no output, no work dir): its recipe hands it `--make "$(MAKE)"`, and GNU make
RUNS a recipe line naming $(MAKE) even under those flags, expecting a recursive make that honours them (MAKEFLAGS' first word).
Until W1334 ST1 it ran every mutant under suite_stamp's `make -j1 -n -B` (the row's recipe fingerprint): the fingerprint timed out
after 120 s, so the row was never stamped (gate 2iz), and each such run left a build/scratch/profile.mut.<pid> directory.
The work dir is removed by the recipe on rc 0 only: a failing run keeps it (the mutants' sources and logs are the evidence).
"""
import argparse, fnmatch, os, re, shlex, shutil, subprocess, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tools"))
import test_slots  # noqa: E402

# (name, file, needle, replacement, the check that must FAIL)
MUTANTS = [
    # ---- the scan made a no-op: nothing is searched, nothing refused
    ("scan_noop", "pf_scan.c", "bool pf_scan_json(const struct pf_needles *s, const char *text, u32 n, struct pf_hit *hit)\n{",
     "bool pf_scan_json(const struct pf_needles *s, const char *text, u32 n, struct pf_hit *hit)\n{\n\tif (n) return true;",
     "pf:serial-in-equipment-id*"),
    # ---- a needle notation dropped: text, hex, base64, the serial's forms, the decoded password, the MAC's EUI-64
    ("no_text_form", "pf_scan.c",
     "if (d->text && (o = d->word && home == H_MODEL ? find_token(h, n, d->b, d->n) : find(h, n, d->b, d->n, true)) >= 0)\n"
     "\t\t\tgoto hit;", "(void)0;", "pf:loid-in-label"),
    ("text_case_exact", "pf_scan.c",
     "(o = d->word && home == H_MODEL ? find_token(h, n, d->b, d->n) : find(h, n, d->b, d->n, true))",
     "(o = d->word && home == H_MODEL ? find_token(h, n, d->b, d->n) : find(h, n, d->b, d->n, false))",
     "pf:serial-any-case"),
    ("no_hex_form", "pf_scan.c", "if ((o = find(g_sq, sn, (const u8 *)f->hex, (u32)strlen(f->hex), true)) >= 0) {",
     "if (0) {", "pf:mac-notation-*"),
    ("no_squeeze_0x", "pf_scan.c", "if ((c == '0' || c == '\\\\') && i + 1 < hn && lower(h[i + 1]) == 'x' && i + 2 < hn && is_hex(h[i + 2])) {",
     "if (0) {", "pf:p1c-*-0x_blank-*"),   # (P1c: a template's \\x escapes are the identity view's too: the 0x notation
                                            #  is the squeeze's alone)
    ("no_base64_form", "pf_scan.c", "\t\tfor (u32 k = 0; k < 3; k++)\n\t\t\tif (strlen(f->b64[k]) >= PF_NEEDLE_MIN",
     "\t\tfor (u32 k = 0; k < 0; k++)\n\t\t\tif (strlen(f->b64[k]) >= PF_NEEDLE_MIN", "pf:serial-base64-align-*"),
    ("base64_one_alignment", "pf_scan.c", "\tfor (u32 k = 0; k < 3; k++)\n\t\tb64_core(b, n, k, f->b64[k], sizeof f->b64[k]);",
     "\tb64_core(b, n, 0, f->b64[0], sizeof f->b64[0]);", "pf:serial-base64-align-[12]"),
    ("serial_no_tail", "pf_scan.c", "\t\tadd(s, name, (const u8 *)t + 4, 8);                   /* its 8-hex tail */", "",
     "pf:serial-tail*"),
    ("serial_no_bytes", "pf_scan.c", "\t\tadd(s, name, b, 8);\n", "\n", "pf:serial-bytes-hex"),
    ("secret_not_decoded", "pf_scan.c", "\t\tif (m >= PF_NEEDLE_MIN) add(s, name, b, m);", "\t\t(void)m;",
     "pf:ploam-text-of-env-notation"),
    ("mac_no_eui64", "pf_scan.c", "\t\tadd(s, name, e, 8);", "\t\t(void)e;", "pf:mac-notation-4"),
    # ---- the skips: said, never silently dropped
    ("short_silent", "pf_scan.c", "\t\tskip(s, name, \"shorter than 6 characters: too short to search for\");", "",
     "pf:skip-short*"),
    # ---- the refusal turned into a mask: a hit no longer refuses (and its field is no longer named)
    ("refusal_masked", "pf_scan.c",
     "\thit->advice = d->word && home != H_OWNER ? ADV_WORD : ADV_CHANGE;\n\treturn false;\n}",
     "\thit->advice = d->word && home != H_OWNER ? ADV_WORD : ADV_CHANGE;\n\treturn true;\n}", "pf:serial-in-equipment-id*"),
    ("refusal_carries_value", "pf_scan.c",
     "\tsnprintf(g_what, sizeof g_what, \"this unit's own value: %s\", d->name);\n\thit->what = g_what;\n\thit->advice",
     "\tsnprintf(g_what, sizeof g_what, \"this unit's own value: %s %.*s\", d->name, (int)d->n, (const char *)d->b);\n"
     "\thit->what = g_what;\n\thit->advice", "pf:refusal-names-never-the-value"),
    # ---- W1334 part P1c: A CREDENTIAL IS KNOWN BY ITS BYTES — each decoder off, each hex notation off, a member skipped, the
    # ordinary-word rule undone or widened, the fail-closed read opened (each a NAMED case of t_p1c / t_p1c_word must fail)
    ("p1c_ident_decoder_off", "pf_scan.c", "\tif (memchr(b, '\\\\', n)) {\n\t\tconst char *p = (const char *)b, *end",
     "\tif (0) {\n\t\tconst char *p = (const char *)b, *end", "pf:p1c-loid-ident_one__x-*"),
    ("p1c_json_decoder_off", "pf_scan.c",
     "\tif (!jv_str(v, (char *)g_str, PF_STR_CAP)) return unreadable(hit, path, U_TEXT);\n\tu32 n = (u32)strlen((const char *)g_str);\n"
     "\tlong k = jv_bytes(v, g_byt, PF_STR_CAP - 1u);",
     "\tif (v.n >= PF_STR_CAP) return unreadable(hit, path, U_TEXT);\n\tmemcpy(g_str, v.p, v.n);\n\tg_str[v.n] = 0;\n\tu32 n = v.n;\n"
     "\tlong k = -1;", "pf:p1c-loid-json__u_all-*"),
    # (P1d: a byte 0x80-0xff of a needle is searched as its UTF-8 character too, in the characters' view: what the bytes view alone
    #  reads now is a string's text after a NUL, which jv_str's text ends at)
    ("p1c_bytes_view_off", "pf_scan.c", "\tif (k >= 0 && ((u32)k != n", "\tif (0 && ((u32)k != n", "pf:p1d-bytes-view-after-nul"),
    ("p1c_binary_needle_not_bytes", "pf_scan.c",
     "\t\tif (!d->text && (o = find(h, n, d->b, d->n, false)) >= 0) goto hit;   /* bytes no text holds: as they are */", "",
     "pf:p1c-serial-wire-ident_render-*"),   # (P1d: the literal spelling, its bytes as UTF-8, is the UTF-8 form's too; the identity
                                             #  view's raw bytes are this search's alone)
    # (P1d: a rows document not walked still meets the JSON-escape view, which reads the PLOAM password's \\" and \\\\ back; what the
    #  walk alone gives is its texts' template view — the LOID's \\s)
    ("p1c_rows_doc_not_walked", "pf_scan.c", "\tbool doc = i < n && (g_str[i] == '{' || g_str[i] == '[') && jv_strict",
     "\tbool doc = 0 && (g_str[i] == '{' || g_str[i] == '[') && jv_strict", "pf:p1c-loid-tmpl_?s-model.mib_rows_text"),
    ("p1c_key_not_scanned", "pf_scan.c",
     "\t\t\tif (!scan_jstr(s, k, kp, sizeof kp, depth, false, H_KEY, hit)) return false;   /* profile-mutant:key_scan */",
     "\t\t\t(void)0;", "pf:value-in-a-key"),
    ("p1c_member_skipped", "pf_scan.c",
     "\t\tidx++;\n\t\tif (!walk(s, x, path, (u32)strlen(path), cap, depth + 1, hit)) return false;",
     "\t\tidx++;\n\t\tif (strstr(path, \"changes\")) {\n\t\t\tpath[plen] = 0;\n\t\t\tcontinue;\n\t\t}\n"
     "\t\tif (!walk(s, x, path, (u32)strlen(path), cap, depth + 1, hit)) return false;", "pf:p1c-lpwd-json__u_one-changes*"),
    ("p1c_hex_blank_off", "pf_scan.c", "\t\tif (c == ' ' || c == '\\t'", "\t\tif (c == '\\t'", "pf:p1c-*-hex_blank-*"),
    ("p1c_hex_colon_off", "pf_scan.c", "c == ':' || c == '-'", "c == '-'", "pf:p1c-*-hex_colon-*"),
    ("p1c_hex_dash_off", "pf_scan.c", "c == '-' || c == '.'", "c == '.'", "pf:p1c-*-hex_dash-*"),
    ("p1c_hex_comma_joined", "pf_scan.c", " || c == '.') continue;", " || c == '.' || c == ',') continue;",
     "pf:p1c-word-ids-array-clean*"),
    ("p1c_hex_case_exact", "pf_scan.c", "if ((o = find(g_sq, sn, (const u8 *)f->hex, (u32)strlen(f->hex), true)) >= 0) {",
     "if ((o = find(g_sq, sn, (const u8 *)f->hex, (u32)strlen(f->hex), false)) >= 0) {", "pf:p1c-*-HEX-*"),
    ("p1c_word_any_case_everywhere", "pf_scan.c",
     "(o = d->word && home == H_MODEL ? find_token(h, n, d->b, d->n) : find(h, n, d->b, d->n, true))",
     "(o = find(h, n, d->b, d->n, true))", "pf:p1c-word-model-other-case-clean"),
    ("p1c_word_token_any_case", "pf_scan.c", "\t\tif (!memcmp(h + i, k, kn) && (i == 0",
     "\t\tif (lower(h[i]) == lower(k[0]) && (i == 0", "pf:p1c-word-model-other-case-clean"),
    ("p1c_word_token_unbounded", "pf_scan.c",
     "if (!memcmp(h + i, k, kn) && (i == 0 || !(is_alnum(h[i - 1]) || h[i - 1] == '_')) &&\n"
     "\t\t    (i + kn == hn || !(is_alnum(h[i + kn]) || h[i + kn] == '_')))",
     "if (!memcmp(h + i, k, kn))", "pf:p1c-word-model-inside-a-word-clean"),
    ("p1c_owner_home_off", "pf_scan.c", "\t\treturn str_eq(p, \"].to\") || str_eq(p, \"].row\");", "\t\treturn false;",
     "pf:p1c-word-owner-inside-a-word-refused"),
    ("p1c_word_advice_off", "pf_scan.c", "\thit->advice = d->word && home != H_OWNER ? ADV_WORD : ADV_CHANGE;\n\treturn false;",
     "\thit->advice = ADV_CHANGE;\n\treturn false;", "pf:p1c-word-advice-model*"),
    ("p1c_unreadable_fail_open", "pf_scan.c",
     "\tif (k < 0 && find((const u8 *)v.p, v.n, (const u8 *)\"\\\\u0000\", 6, true) >= 0)", "\tif (0)",
     "pf:p1c-unreadable-refused*"),
    # THE TEMPLATE GRAMMAR (P1c, commit 2): the view off, the members that hold a template's text not named, one escape of the
    # loader's decoder dropped (omng_mibtok.h: its \s, its \0, its \x — a dropped escape is an "other" one: the token is then
    # not parsed, so it stays as written)
    ("p1c_tmpl_view_off", "pf_scan.c", "\tif (!tmpl) return true;   /* profile-mutant:tmpl_view */", "\treturn true;",
     "pf:p1c-loid-tmpl_?s-*"),
    ("p1c_tmpl_rows_unnamed", "pf_scan.c", " || strstr(path, \"mib_rows_text.texts.\") != NULL;", ";",
     "pf:p1c-loid-tmpl_?s-model.mib_rows_text"),
    ("p1c_tmpl_file_untold", "pf_scan.c",
     "\tbool ok = scan_string(s, field, (const u8 *)text, n, true, H_MODEL, true, true, hit);",
     "\tbool ok = scan_string(s, field, (const u8 *)text, n, true, H_MODEL, false, true, hit);", "pf:p1c-loid-tmpl_?s-a_template_file"),
    ("p1c_tmpl_escape_s_dropped", "omng_mibtok.h", "\t\t\t} else if (p[1] == 's') {", "\t\t\t} else if (0) {",
     "pf:p1c-loid-tmpl_?s-*"),
    ("p1c_tmpl_escape_0_dropped", "omng_mibtok.h", "\t\t\tif (p[1] == '0') {", "\t\t\tif (0) {", "pf:p1c-loid-tmpl_mix-*"),
    ("p1c_tmpl_escape_x_dropped", "omng_mibtok.h", "\t\t\t} else if (p[1] == 'x') {", "\t\t\t} else if (0) {",
     "pf:p1c-loid-tmpl_mix-*"),
    # W1334 part P1d (the second reader's findings): the template read as the loader reads it — its tokenizer swapped back for the
    # blank split, the quote's end and the '#' cut each off (omng_mibtok.h), a token the decoder refuses kept as it is written; the
    # JSON-escape view off, its repetition off; the UTF-8 spelling of a byte needle off; a key named by its text, scanned by the
    # model's rule; the depth limit opened
    ("p1d_tokenizer_blank_split", "pf_scan.c",
     "\t\t\tchar *tok = cl >= 2 ? omng_mibtok_next(&st, g_line) : NULL;   /* profile-mutant:tokenizer */",
     "\t\t\t(void)cl;\n\t\t\tfor (char *q = g_line, *e; *q; q = e) {\n\t\t\t\tu32 dl = 0;\n"
     "\t\t\t\twhile (*q == ' ' || *q == '\\n' || *q == '\\r') q++;\n\t\t\t\tfor (e = q; *e && *e != ' ' && *e != '\\n' && *e != '\\r'; e++) {}\n"
     "\t\t\t\tif (e == q) break;\n\t\t\t\tchar c = *e;\n\t\t\t\t*e = 0;\n\t\t\t\tif (omng_mibtok_decode(q, &dl)) return false;\n"
     "\t\t\t\tif (o && out[o - 1] != '\\n') out[o++] = ' ';\n\t\t\t\tmemcpy(out + o, q, dl);\n\t\t\t\to += dl;\n\t\t\t\t*e = c;\n\t\t\t}\n"
     "\t\t\tchar *tok = NULL;\n\t\t\t(void)st;", "pf:p1d-a1-quote-glued-long"),
    ("p1d_tok_quote_off", "omng_mibtok.h", "\tif (*begin == '\\'' || *begin == '\"') {", "\tif (0) {", "pf:p1d-a1-*quote-glued*"),
    ("p1d_cut_hash_off", "omng_mibtok.h", "if (*p_ == '#') {", "if (0) {", "pf:p1d-a1-*hash*"),
    ("p1d_tmpl_refused_kept", "pf_scan.c", "\t\t*bad = true;   /* profile-mutant:tmpl_refused */", "\t\t(void)bad;",
     "pf:p1d-tmpl-refused-token-*"),
    ("p1d_esc_view_off", "pf_scan.c", "\tfor (u32 r = 0; esc && memchr(cur, '\\\\', cn); r++) {   /* profile-mutant:esc_view */",
     "\tfor (u32 r = 0; 0 && memchr(cur, '\\\\', cn); r++) {", "pf:p1d-d10-inner-bad"),
    ("p1d_esc_again_off", "pf_scan.c", "\t\tcur = nx;   /* profile-mutant:esc_again */", "\t\tbreak;", "pf:p1d-escaped-twice"),
    ("p1d_esc_inplace_copied", "pf_scan.c", "\t\tif (keep) {   /* (\"\\\\u\" as written: written, not copied",
     "\t\tif (keep) {\n\t\t\tmemmove(out + o, b + cut, 2);\n\t\t\to += 2;\n\t\t}\n\t\tif (0) {   /* (", "pf:p1d-escape-in-place-kept"),
    ("p1d_utf8_form_off", "pf_scan.c",
     "\t\tif (f->u8n && (o = find(h, n, f->u8, f->u8n, false)) >= 0) goto hit;  /* profile-mutant:utf8_form */", "",
     "pf:p1d-a3-*"),
    ("p1d_key_named_by_text", "pf_scan.c",
     "\t\t\tsnprintf(kp, sizeof kp, \"the name of a member in %s\", l ? path : \"the file\");   /* profile-mutant:key_named */",
     "\t\t\tsnprintf(kp, sizeof kp, \"%s%s%.*s\", l ? path : \"\", l ? \".\" : \"\", (int)(k.n - 2u), k.p + 1);", "pf:p1d-b*"),
    ("p1d_key_model_rule", "pf_scan.c",
     "\t\t\tif (!scan_jstr(s, k, kp, sizeof kp, depth, false, H_KEY, hit)) return false;   /* profile-mutant:key_scan */",
     "\t\t\tif (!scan_jstr(s, k, kp, sizeof kp, depth, false, H_MODEL, hit)) return false;", "pf:p1d-b5-word-inside-a-name"),
    ("p1d_depth_open", "pf_scan.c", "\tif (depth > 32) return unreadable(hit, path, U_DEEP);   /* profile-mutant:depth */",
     "\tif (depth > 32) return true;", "pf:p1d-deep-refused"),
    # ---- the shapes
    ("no_serial_shape", "pf_scan.c", "\t\t\tif (serial_at(b, n, i)) return", "\t\t\tif (0) return", "pf:shape-serial-in-template"),
    ("no_mac_shape", "pf_scan.c", "\t\tif ((i == 0 || !is_alnum(b[i - 1])) && mac_at(b, n, i))", "\t\tif (0)", "pf:shape-mac-*"),
    ("mac_shape_takes_multicast", "pf_scan.c", "\treturn !(hexval(b[i + 1]) & 1u);", "\treturn true;", "pf:shape-control-*"),
    ("no_base64_shape", "pf_scan.c", "\t\t\tif (hit) return \"a long run of encoded data (base64)\";", "\t\t\t(void)hit;",
     "pf:shape-base64-run"),
    ("base64_shape_takes_names", "pf_scan.c", "(sym || pad || nd >= 3u || len >= 40u)", "(true)", "pf:shipped-library-clean*"),
    # W1433 part AU1: the bytes view searched for this unit's values only again (a shape after a \u0000 passes)
    ("bytes_view_no_shapes", "pf_scan.c",
     "\t\tif (!scan_string(s, at, g_byt, (u32)k, shapes, home, tmpl, !doc, hit)) return false;   /* profile-mutant:bytes_shapes */",
     "\t\tif (!views(s, at, g_byt, (u32)k, home, tmpl, !doc, hit)) return false;", "pf:shape-after-nul-*"),
    # ---- the allow-list opened; the forced fields
    ("allow_list_open", "pf_doc.c", "\tif (n == 3 && !memcmp(key, \"mib\", 3)) return false;", "\treturn true;", "pf:deny-*"),
    ("provenance_kept", "pf_doc.c", "\t\t\t\tif (jv_str(k, key, sizeof key) && pf_is_text_key(key, (u32)strlen(key))) {",
     "\t\t\t\tif (0) {", "pf:writer-no-provenance"),
    ("evidence_kept", "pf_doc.c", "\tsb_puts(sb, \",\\\"evidence\\\":\\\"provisional\\\"},\\\"model\\\":{\\\"id\\\":\");",
     "\tsb_puts(sb, \"},\\\"model\\\":{\\\"id\\\":\");",
     "pf:writer-evidence-provisional"),
    ("name_not_forced", "pf_doc.c", "\tif (name[2] == 'x' && name[3] == '_') memmove(name, name + 2, strlen(name + 2) + 1);\n\telse memcpy(name, \"x_\", 2);\n\tif (!pf_name_ok(name)) {\n\t\tsnprintf(why, cap, \"the profile's name",
     "\tmemmove(name, name + 2, strlen(name + 2) + 1);\n\tif (!pf_name_ok(name) && 0) {\n\t\tsnprintf(why, cap, \"the profile's name",
     "pf:import-shipped-name-and-evidence-forced"),
    ("unknown_field_taken", "pf_doc.c", "\t\t\tif (!pf_device_key_ok(key, kn)) {\n\t\t\t\tsnprintf(why, cap, \"the profile has a field",
     "\t\t\tif (0) {\n\t\t\t\tsnprintf(why, cap, \"the profile has a field", "pf:refuse-unknown-field"),
    # ---- W1432 §5 (part P1b) THE PLAN: THE resolver's answer projected — persona.cells[] rows with `same` false
    ("plan_same_true_carried", "pf_doc.c", "\t\t\tif (!jv_get(x, \"same\", &v) || !jv_bool(v, &b) || b)   /* profile-mutant:plan_same_false */",
     "\t\t\tif (!jv_get(x, \"same\", &v) || !jv_bool(v, &b))", "pf:plan-same-true-and-null-not-carried"),
    ("plan_shape_row_dropped", "pf_doc.c",
     "\t\t\tif (!jv_get(x, \"id\", &id) || !jv_get(x, \"owner\", &ow) || !jv_get(x, \"model\", &md))",
     "\t\t\tif (!jv_get(x, \"id\", &id) || (id.n > 7 && !memcmp(id.p, \"\\\"shape.\", 7)) || !jv_get(x, \"owner\", &ow) || "
     "!jv_get(x, \"model\", &md))", "pf:plan-shape-row"),
    # the applet's own comparison back: the owner's value against the model's by text, `same` not read
    ("plan_own_comparison", "pf_doc.c", "\t\t\tif (!jv_get(x, \"same\", &v) || !jv_bool(v, &b) || b)   /* profile-mutant:plan_same_false */",
     "\t\t\tstruct jv o1, m1;\n\t\t\t(void)b; (void)v;\n\t\t\tif (!jv_get(x, \"owner.value\", &o1) || !jv_get(x, \"model.value\", &m1) || "
     "(o1.n == m1.n && !memcmp(o1.p, m1.p, o1.n)))", "pf:plan-same-true-and-null-not-carried"),
    # W1334 Part 4: an older format has ONE plain reason, read before any member (an export; an installed profile)
    ("import_earlier_unsaid", "pf_doc.c",
     "\tif (jv_get(doc, \"format\", &v) && jv_s64(v, &fmt) && fmt >= 1 && fmt < PROFILE_FORMAT)\n\t\treturn fail(why, cap, \"the export was \" PROFILE_FORMAT_EARLIER) ? 0 : -1;",
     "\tif (0)\n\t\treturn -1;", "pf:import-earlier-format"),
]

PF_FILES = ("pf_scan.c", "pf_doc.c", "pf.h")
# a header of src/common a mutant may name (copied beside the copy of src/profile: pf_scan.c's #include "…" finds it there first)
COMMON_FILES = ("omng_mibtok.h",)
# (name, file, needle, replacement, profile_test group, fnmatch over that group's FAIL check names)
BOX_MUTANTS = [
    # W1334 part M7 (a0): the A0h serial needle read as TEXT (jv_str: an escaped byte >= 0x80 is UTF-8, not the EEPROM's byte)
    # where the stated inverse of the writer (lib/json jv_bytes) reads bytes — the privacy group's invented serial ZQ\xe9A0SN7788
    # in a template row (hex) and a get value (base64) is then not found (M7.md: "privacy 26 checks, 2 failed" by hand)
    ("a0_serial_read_as_text", "profile.c",
     "} else if (jv_get(doc, P[i][0], &x) && (k = jv_bytes(x, (u8 *)v, sizeof v - 1u)) >= 0) {\n\t\t\t\tv[k] = 0;",
     "} else if (jv_get(doc, P[i][0], &x) && jv_str(x, v, sizeof v) && (k = 0) == 0) {\n\t\t\t\t(void)k;", "privacy",
     "refused, field named: the A0h serial with a byte 0x80-0xff*"),
    # W1334 §5.6 "Writers": an import's trial writes the base alone — a word more on the journal's command line types an owner
    # option (the trial group's exact argv)
    ("trial_types_an_option", "profile.c", "\tav[ac++] = pw;\n\tsnprintf(note, sizeof note, \"import %s\", x->imp.name);",
     "\tav[ac++] = pw;\n\tav[ac++] = \"uci:gpon.onu.omcc_version=\";\n\tsnprintf(note, sizeof note, \"import %s\", x->imp.name);",
     "trial", "the journal is asked once: try profile:<full path>*"),
    # remove refused while a setting uses the model (the model setting, a custom profile's base)
    ("remove_in_use_taken", "profile.c", "\tif (nn > 0) {   /* profile-mutant:remove_named */", "\tif (0) {", "refusals",
     "remove of the model in use: refused*"),
    # try: a custom profile's keys judged before the journal is asked
    # W1334 part P1c: FS.com's env names (a unit flashed from its firmware keeps its credentials there) learned
    # W1334 part P1d: import scans the file FIRST — moved after the reader, the reader's refusal names the member (its key's text)
    ("p1d_import_scan_after_read", "profile.c",
     "\tif (!pf_scan_file(&x->s, x->text, x->n, &h)) return refuse_scan(&h, &x->s, false);   /* profile-mutant:import_scan_first */\n"
     "\tx->devb = malloc(PF_DEVICE_MAX + 1);\n\tif (!x->devb) return done_err(RC_FAIL, \"failed\", NULL, \"out of memory\");\n"
     "\tsb_init(&x->dev, x->devb, PF_DEVICE_MAX + 1);\n\tif (pf_import_read(x->text, x->n, &x->imp, &x->dev, why, sizeof why))\n"
     "\t\treturn done_err(RC_LOADER, \"refused\", NULL, \"%s\", why);",
     "\tx->devb = malloc(PF_DEVICE_MAX + 1);\n\tif (!x->devb) return done_err(RC_FAIL, \"failed\", NULL, \"out of memory\");\n"
     "\tsb_init(&x->dev, x->devb, PF_DEVICE_MAX + 1);\n\tif (pf_import_read(x->text, x->n, &x->imp, &x->dev, why, sizeof why))\n"
     "\t\treturn done_err(RC_LOADER, \"refused\", NULL, \"%s\", why);\n"
     "\tif (!pf_scan_file(&x->s, x->text, x->n, &h)) return refuse_scan(&h, &x->s, false);", "privacy",
     "P1d import scans first*"),
    ("p1c_fs_names_unlearned", "profile.c",
     "\tpf_needle_add(s, \"the LOID password\", PF_V_TEXT, env_get(\"onu_loid_password\"));", "", "privacy",
     "P1c learned from the boot loader's settings: FS.com's onu_loid_password*"),
    # W1334 part O9 (b): the journal's refusal code lost again (every refusal trial-failed)
    ("journal_code_lost", "profile.c", "\t\t\treturn PASS[i];   /* profile-mutant:journal_code */", "\t\t\tbreak;", "trial",
     "the journal refuses: its code experiment-open passed*"),
    # W1433 part AU1: the reader sized by stat() again (the kernel's files state 0: nothing read, no address searched), and a needle
    # source that cannot be read taken as "nothing to search for"
    ("slurp_sized_by_stat", "profile.c", "\t\tssize_t r = read(fd, b + got, cap - got);   /* profile-mutant:slurp_to_eof */",
     "\t\tssize_t r = got >= (size_t)st.st_size ? 0 : read(fd, b + got, cap - got);", "privacy",
     "AU1 the kernel's files read to their end*"),
    ("source_failure_silent", "profile.c", "\tif (*t || e == -ENOENT) return true;   /* profile-mutant:source_loud */",
     "\treturn true;", "privacy", "AU1 a needle source that cannot be read refuses*"),
    ("try_section_unjudged", "profile.c",
     "\tif (omng_draft_section(&d, opt_get(NULL, \"gpon.onu.persona\"), why, sizeof why))   /* profile-mutant:try_section */",
     "\tif (0)", "try", "try: a key of another custom profile is refused*"),
]
# W1432 §5 (part P1b): THE LOADER's ONE-SHOT (omcid_main.c check_profile --resolve) — omcid relinked from a copy of build/mips with
# the mutated file (OMCID_MAIN_SRC; OMCID_PURE_SRC as the tree's make computes it), profile_test.py's group run with --omcid on it
OMCID_MUTANTS = [
    # the candidate not in the view: the second library refresh through the daemon's own lister and reader
    ("cand_not_in_view", "omcid_main.c", "cand_read, cand_list, &cd);   /* omcid-mutant:cand_view */",
     "lib_read, lib_list, NULL);   (void)cand_read; (void)cand_list;", "plan", "*the plan's overrides*"),
    # the draft not laid: the saved settings resolved without gpon.onu.persona = the candidate
    ("cand_draft_not_laid", "omcid_main.c", "\tsnprintf(dt, sizeof dt, \"{\\\"gpon.onu.persona\\\":\\\"%s\\\"}\", name);   /* omcid-mutant:cand_draft */",
     "\tsnprintf(dt, sizeof dt, \"{}%.0s\", name);", "plan", "*the plan's overrides*"),
    # a fifth document taken silently: the count of the others never reaches the loader's four
    ("cand_fifth_taken", "omcid_main.c", "strcmp(s, file))   /* omcid-mutant:cand_fifth */", "strcmp(s, file) && 0)", "plan",
     "refused: a fifth document*"),
]
BOX_FILES = ("profile.c",) + PF_FILES


def build_run(a, srcdir, out):
    """build pf_test from srcdir's copy of src/profile; -> (built, the FAIL names, its output)"""
    exe = os.path.join(out, "pf_test")
    pure = [os.path.join(srcdir, os.path.basename(p)) if os.path.basename(p) in PF_FILES and "/profile/" in p else
            os.path.join(a.top, p) if not os.path.isabs(p) else p for p in a.pure.split()]
    cmd = shlex.split(a.host_cc) + ["-I" + srcdir, "-o", exe, os.path.join(a.top, "src/profile/test/pf_test.c")] + pure
    b = subprocess.run(cmd, cwd=a.top, capture_output=True, text=True)
    if b.returncode != 0:
        return False, set(), b.stderr[-1500:]
    args = [exe]
    if a.library:
        args += ["--library", a.library]
    if a.persona_dir:
        args += ["--persona-dir", a.persona_dir]
    r = subprocess.run(args, cwd=a.top, capture_output=True, text=True, timeout=300)
    fails = set(m.group(1) for m in re.finditer(r"^FAIL (pf:\S+)", r.stderr, re.M))
    return True, fails, r.stderr[-1500:]


def mutate(a, m):
    name, f, needle, rep, want = m
    d = os.path.join(a.work, name)
    src = os.path.join(d, "src")
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(src)
    for x in PF_FILES:
        shutil.copy(os.path.join(a.top, "src/profile", x), src)
    for x in COMMON_FILES:
        shutil.copy(os.path.join(a.top, "src/common", x), src)
    p = os.path.join(src, f)
    t = open(p).read()
    if t.count(needle) != 1:
        return name, "broken", "the needle occurs %d times in %s" % (t.count(needle), f)
    open(p, "w").write(t.replace(needle, rep))
    ok, fails, out = build_run(a, src, d)
    if not ok:
        return name, "broken", "the mutant does not build: " + out
    hit = [x for x in fails if fnmatch.fnmatch(x, want)]
    return name, ("caught" if hit else "survived"), ("%s failed" % ", ".join(sorted(hit))) if hit else (
        "none of %s failed (failed: %s)" % (want, ", ".join(sorted(fails)) or "nothing"))


def box_mutate(a, m):
    """relink the mips omng from a copy of --box-bm with the mutated profile.c; run profile_test.py's group on it"""
    name, f, needle, rep, group, want = m
    d = os.path.join(a.work, "box_" + name)
    src, bm = os.path.join(d, "src"), os.path.join(d, "bm")
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(src)
    for x in BOX_FILES:
        shutil.copy(os.path.join(a.top, "src/profile", x), src)
    p = os.path.join(src, f)
    t = open(p).read()
    if t.count(needle) != 1:
        return name, "broken", "the needle occurs %d times in %s" % (t.count(needle), f)
    open(p, "w").write(t.replace(needle, rep))
    shutil.copytree(a.box_bm, bm, symlinks=True)       # copy2: mtimes kept — make rebuilds the profile applet alone
    b = subprocess.run([a.make, "-C", a.top, "--no-print-directory", "BM=" + bm,
                        "OMNG_SRC_profile=" + " ".join(os.path.join(src, x) for x in ("profile.c", "pf_scan.c", "pf_doc.c")),
                        os.path.join(bm, "omng")], capture_output=True, text=True)
    if b.returncode != 0:
        return name, "broken", "the mutant omng does not build: " + (b.stderr or b.stdout)[-1200:]
    cmd = ([a.qemu_guard, "--"] if a.qemu_guard else []) + [
        sys.executable, os.path.join(a.top, "src/profile/test/profile_test.py"), "--omng", os.path.join(bm, "omng"),
        "--rootfs", a.rootfs, "--library", a.library, "--persona-dir", a.persona_dir, "--work", os.path.join(d, "box"),
        "--groups", group]
    r = subprocess.run(cmd, cwd=a.top, capture_output=True, text=True, timeout=1800)
    if r.returncode == 2 or "BROKEN PROBE" in r.stdout:
        return name, "broken", "profile_test: " + r.stdout[-800:]
    hit = [m2.group(1) for m2 in re.finditer(r"^\s*FAIL %s: (.+)$" % re.escape(group), r.stdout, re.M)
           if fnmatch.fnmatch(m2.group(1), want)]
    return name, ("caught" if hit and r.returncode == 1 else "survived"), (
        "%d %s check(s) failed: %s" % (len(hit), group, "; ".join(h[:80] for h in hit[:3])) if hit else
        "no %s check failed (rc %d)" % (group, r.returncode))


def omcid_mutate(a, m):
    """relink the MIPS omcid from a copy of --box-bm with the mutated omcid_main.c; run profile_test.py's group with --omcid on it"""
    name, f, needle, rep_, group, want = m
    d = os.path.join(a.work, "omcid_" + name)
    srcd, bm = os.path.join(d, "src", "omcid"), os.path.join(d, "bm")
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(srcd)
    os.symlink(os.path.join(a.top, "src", "common"), os.path.join(d, "src", "common"))   # (its "../common/…" includes)
    t = open(os.path.join(a.top, "src/omcid", f)).read()
    if t.count(needle) != 1:
        return name, "broken", "the needle occurs %d times in %s" % (t.count(needle), f)
    open(os.path.join(srcd, f), "w").write(t.replace(needle, rep_))
    shutil.copytree(a.box_bm, bm, symlinks=True)
    pv = subprocess.run([a.make, "-s", "--no-print-directory", "-C", a.top, "--eval", "print-%: ; @echo $($*)",
                         "print-OMCID_PURE_SRC"], capture_output=True, text=True)
    if pv.returncode or not pv.stdout.strip():
        return name, "broken", "make cannot print OMCID_PURE_SRC: " + pv.stderr[-300:]
    b = subprocess.run([a.make, "-C", a.top, "--no-print-directory", "BM=" + bm, "OMCID_MAIN_SRC=" + os.path.join(srcd, f),
                        "OMCID_PURE_SRC=" + pv.stdout.strip(), os.path.join(bm, "omcid")], capture_output=True, text=True)
    if b.returncode != 0:
        return name, "broken", "the mutant omcid does not build: " + (b.stderr or b.stdout)[-1200:]
    cmd = ([a.qemu_guard, "--"] if a.qemu_guard else []) + [
        sys.executable, os.path.join(a.top, "src/profile/test/profile_test.py"), "--omng", os.path.join(a.box_bm, "omng"),
        "--omcid", os.path.join(bm, "omcid"), "--rootfs", a.rootfs, "--library", a.library, "--persona-dir", a.persona_dir,
        "--work", os.path.join(d, "box"), "--groups", group]
    r = subprocess.run(cmd, cwd=a.top, capture_output=True, text=True, timeout=3600)
    hit = [m2.group(1) for m2 in re.finditer(r"^\s*FAIL %s: (.+)$" % re.escape(group), r.stdout, re.M)
           if fnmatch.fnmatch(m2.group(1), want)]
    if r.returncode == 2 or "BROKEN PROBE" in r.stdout:
        return name, "broken", "profile_test: " + r.stdout[-800:]
    return name, ("caught" if hit and r.returncode == 1 else "survived"), (
        "%d %s check(s) failed: %s" % (len(hit), group, "; ".join(h[:80] for h in hit[:3])) if hit else
        "no %s check failed (rc %d)" % (group, r.returncode))


def make_dry_run(env=None):
    """is this a recipe line make runs only because it names $(MAKE), under -n / -q / -t? GNU make puts its one-letter flags
    first in MAKEFLAGS, without a dash (`Bn -j1 …`); with none the value starts with a space or a dash (` -j3 …`, `-- X=n`)"""
    mf = (os.environ if env is None else env).get("MAKEFLAGS", "")
    if not mf or mf[0] in " -":
        return False
    first = mf.split()[0]
    return "=" not in first and any(c in first for c in "nqt")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--top", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--host-cc", required=True)
    ap.add_argument("--pure", required=True)
    ap.add_argument("--library")
    ap.add_argument("--persona-dir")
    ap.add_argument("--box-bm", help="build/mips of a built tree (the box mutants relink omng from a copy of it)")
    ap.add_argument("--rootfs", help="the image's root (profile_test.py's --rootfs)")
    ap.add_argument("--make", default="make")
    ap.add_argument("--qemu-guard", help="port_scoping/scripts/host_guard.sh: profile_test runs qemu")
    try:
        a = ap.parse_args()
    except SystemExit as e:
        sys.exit(0 if e.code == 0 else 3)
    if make_dry_run():
        sys.exit(0)
    a.top = os.path.abspath(a.top)
    os.makedirs(a.work, exist_ok=True)
    ctl = os.path.join(a.work, "control")
    os.makedirs(ctl, exist_ok=True)
    ok, fails, out = build_run(a, os.path.join(a.top, "src/profile"), ctl)
    if not ok or fails:
        print("BROKEN PROBE: the unmutated control %s: %s" % ("does not build" if not ok else "fails " + ", ".join(sorted(fails)),
                                                                out))
        sys.exit(2)
    res = test_slots.pmap(lambda m: mutate(a, m), MUTANTS, label="pf_mutate")
    if a.box_bm and a.rootfs and a.library and a.persona_dir:
        a.box_bm = os.path.abspath(a.box_bm)
        res += [box_mutate(a, m) for m in BOX_MUTANTS]      # one at a time: each relinks omng and runs qemu
        res += [omcid_mutate(a, m) for m in OMCID_MUTANTS]  # (each relinks omcid)
    else:
        res += [(m[0], "broken", "NOT RUN: a box mutant needs --box-bm, --rootfs, --library and --persona-dir")
                for m in BOX_MUTANTS + OMCID_MUTANTS]
    bad = broken = 0
    for name, verdict, why in res:
        print("%-28s %-9s %s" % (name, verdict, why))
        bad += verdict == "survived"
        broken += verdict == "broken"
    print("pf_mutate: %d mutants, %d caught, %d survived, %d broken" % (len(res), len(res) - bad - broken, bad, broken))
    sys.exit(2 if broken else 1 if bad else 0)


if __name__ == "__main__":
    main()
