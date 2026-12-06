#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""strip_uc_test.py — the unit's personal-data strippers against the reference (status_check.strip_personal, python),
document by document: strip_personal.uc (ucode; task #453 residual, W509, 2026-09-25) and omng_strip (C, the one pon_watch
runs since TASKS #466 item 1, W529, 2026-09-26).

    strip_uc_test.py [--ucode PATH | --qemu QEMU --root ROOT] [--uc FILE] [--fixtures DIR] [--mutants] [--require]
                     [--c-host BIN] [--c-mips BIN] [--c-lib BIN] [--c-lib-mips BIN] [--c-mutants-cc CMD] [--time N]

  --ucode PATH      a ucode binary for this host (none is built today: OpenWrt builds ucode for the TARGET only)
  --qemu, --root    otherwise run the TARGET's own ucode (ROOT/usr/bin/ucode, its libucode, json-c and fs.so — the
                    bytes the image ships) under user-mode qemu (-cpu 34Kf: the userland is built -mdsp, qemu's default
                    MIPS CPU has no DSP ASE and dies with SIGILL)
  --fixtures DIR    also every DIR/<tool>/<tool>.json (the producers' documents from `make test-status-json`)
  --mutants         then prove the test can fail: each entry of MUTANTS (a one-place edit of the .uc) must make at
                    least one case fail; an anchor that no longer matches is BROKEN PROBE. A mutant's run stops at its first
                    failing case (the hand-written cases first, then the fixtures, each smallest first: first_failure); one
                    NOT caught runs every case
  --require         no ucode to run is a failure (rc 2) instead of a skip (with a C binary given: no stripper at all)
  --c-host BIN      also run omng_strip built for this host (build/host/omng_strip, ASan/UBSan) on every case
  --c-mips BIN      also run the MIPS omng_strip (build/mips/omng_strip, what the image ships) under --qemu on every case
  --c-lib BIN       also libomng_strip (the library the logger links, W891) through src/common/strip_lib_test.c built for
                    this host: (1) as one more C runner on every case (its command line is the program's), and (2) the
                    BATCH check — ONE process compiles the schema once per mode and strips every case (and the fuzz set)
                    in a shuffled order; each output must equal the C host program's stdout BYTE FOR BYTE and each refusal
                    a refusal there (needs --c-host)
  --c-lib-mips BIN  the same with strip_lib_test linked against the MIPS build/mips/libomng_strip.a (what the image's
                    pon_watch links), under --qemu
  --c-mutants-cc C  then prove the C runs can fail: each entry of C_MUTANTS (a one-place edit of omng_strip.c) is built
                    with C (a command with {src} and {out}, run from the current directory) and must make a case fail (its
                    run stops at the first, as --mutants') or, when none does, a C-only check
  --fuzz N          also N random mutations (byte flips, inserts, deletes, splices; seed 529, repeatable) of the
                    fixture, schema-built and edge-case documents through every C binary, each held to the reference
                    (a variant python refuses for its recursion limit is skipped)
  --time N          after the checks: strip each fixture document and the full-size events.json N times with every
                    stripper, print the mean and the minimum per document (the runner's cost, qemu start included)
For a C binary each case is also held to the C tool's own promises: the case outcomes above, and its stdout BYTE-IDENTICAL to
the .uc's when the .uc runs too (both copy the producer's tokens; python re-prints, so it is compared as structure), else to the
C host program's (--c-host): `make test-common-strip-uc` holds the host program to the .uc, `make test-common-strip-c` every
other C build to the host program, so the .uc runs once in the behaviour suite.
C-only cases: schema files the C tool must refuse (C_SCHEMA_CASES), a document over its 1 MiB limit (refused), one at
~900 KB (equal to the reference: the work memory is sized from the input), and nesting 200000 deep under an unknown key
(accepted without recursion; python itself refuses it for its recursion limit, so the expectation is the same document
without that key).

For every case the reference decides the expectation: python's json.loads (the file read as latin-1, as
status_check.py --strip-personal reads it) then strip_personal(); a document python refuses (not JSON, not an object,
an unknown tool) must make the ucode script exit non-zero with NOTHING on stdout. Otherwise the ucode output must be one
line ending in "\\n", parse (as latin-1) to the same ORDERED structure with the same types (int / float / bool / str /
null are distinct; NaN equals NaN), and carry no planted marker. Each hand-written case also declares what it expects,
and a case where python disagrees with its own declaration is a FIXTURE error (the fixture, not the stripper, is wrong).
Cases: the fixture documents (if present), one schema-built document per tool, the same with a marker planted in every
personal field, another in every SECRET field (TASKS #521) and unknown keys at every object level, a full-size events.json,
and the edge cases in EDGE / REFUSE — and the non-edge ones again in the CONSENT mode (--keep-personal: personal kept,
secret still removed; a case's tool reads "keep:<tool>" there), with secret-shaped edge cases in both modes.
rc 0 all agree (and every mutant was killed) · 1 a disagreement · 2 BROKEN PROBE (no ucode with --require, a mutant
anchor drifted, a mutant survived or did not build, or a fixture declaration contradicted by the reference).
LIMITS: equality with the reference is the claim; the reference's own rule is proven by status_check.py --selftest*.
Inputs python refuses only for implementation limits (recursion depth, > 4300-digit integers) are not cases: the .uc
accepts them (its header). Timing is reported under the chosen runners on THIS host, not the unit (qemu-mips translates
every instruction; the unit's own figure is measured there). The C mutants are built for the host only (the MIPS binary is
proven by the same cases, unmutated).
"""
import argparse, concurrent.futures, json, math, os, random, shlex, shutil, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
import status_check as sc  # noqa: E402
import test_slots  # noqa: E402  (#512: the machine-wide case pool)
import ucode_bc  # noqa: E402  (W657: OMNG_UCODE_BYTECODE=1 runs the .uc as bytecode)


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
import qemu_target  # noqa: E402  (the image's library path under a qemu prefix — Arch's /lib is x86, W1246)

MARK = "ZZPERSONAL7Q"
MARKN = 987654321
SMARK = "ZZSECRET7Q"               # planted in every `secret` field: absent from every output, in both modes
KEEP = "keep:"                     # a case tool "keep:<tool>" runs the stripper with --keep-personal


def split_mode(tool):
    """("keep:ngd_events") -> ("ngd_events", True); ("monitor") -> ("monitor", False)"""
    return (tool[len(KEEP):], True) if tool and tool.startswith(KEEP) else (tool, False)

# one-place edits of strip_personal.uc; each must be caught (name, anchor, replacement)
MUTANTS = [
    ("keeps_personal", "return (leaf_keeps(l, own, auth) && type_ok(l, v)) ? v : DROP;", "return type_ok(l, v) ? v : DROP;"),
    ("keeps_unknown_keys", "if (!dunder(k) && exists(spec, k)) {",
     "if (!exists(spec, k)) { out[k] = v[k]; continue; }\n\t\tif (!dunder(k)) {"),
    ("ignores_defs", "if (type(spec) == 'string' && ord(spec, 0) == 36) {   // \"$name\"", "if (false) {"),
    ("no_leaf_type_check", "return (leaf_keeps(l, own, auth) && type_ok(l, v)) ? v : DROP;", "return leaf_keeps(l, own, auth) ? v : DROP;"),
    ("keeps_unknown_top_level", "\telse continue;\n\tif (y !== DROP) res[k] = y;", "\telse y = doc[k];\n\tif (y !== DROP) res[k] = y;"),
    ("lenient_trailing_comma", "if (state == 1 && c == 125) { val = pop(stack); pop(kst); }",
     "if (c == 125) { val = pop(stack); pop(kst); }"),
    ("raw_on_error", "if (doc === BAD) fail('the document is not strict JSON');",
     "if (doc === BAD) { print(text); fail('the document is not strict JSON'); }"),
    ("scalar_list_unchecked", "if (!type_ok(l, x)) return DROP;", "if (false) return DROP;"),
    ("duplicate_key_first_wins", "top[kst[d - 1]] = val;", "{ if (!exists(top, kst[d - 1])) top[kst[d - 1]] = val; }"),
    # TASKS #521: secret goes in both modes; consent keeps personal
    ("secret_kept_with_consent", "(cls == 'personal' && KEEP_PERSONAL)", "(cls != 'diagnostic' && KEEP_PERSONAL)"),
    ("secret_kept_always", "let keep = cls == 'diagnostic' ||", "let keep = cls == 'diagnostic' || cls == 'secret' ||"),
    ("consent_ignored", "(cls == 'personal' && KEEP_PERSONAL)", "false"),
    # TASKS #523 (W746): own / map / scalar / bare
    ("own_class_ignored", "if (!(k == 'diagnostic' || (KEEP_PERSONAL && k == 'personal'))) return false;", ""),
    ("own_secret_ignored", "return !exists(v, 'secret') || v['secret'] == 'false';", "return true;"),
    ("own_consent_ignored", "(KEEP_PERSONAL && k == 'personal')", "false"),
    ("own_list_ignores_object", "if (!leaf_keeps(l, own, auth))\n\t\t\t\treturn DROP;", "if (!leaf_keeps(l, true, auth))\n\t\t\t\treturn DROP;"),
    ("map_keys_unchecked", "if (!match(k, MAPKEY)) continue;", ""),
    ("map_as_list", "if (is_map(spec)) {\n\t\tif (type(v) != 'object')", "if (false) {\n\t\tif (type(v) != 'object')"),
    ("bare_ignored", "\t\tif (t == tool) bare = true;", ""),
    # W1334 part G1b: authored — the installed marker, the leaf's verdict, the shipped sources
    ("authored_ignored", "function leaf_keeps(l, own, auth) { return l[3] ? own : l[4] ? auth : l[2]; }",
     "function leaf_keeps(l, own, auth) { return l[3] ? own : l[4] ? true : l[2]; }"),
    ("authored_installed_ignored", "\tinst = inst || installed(spec, v);", "\tinst = inst;"),
    ("authored_source_ignored", "canon(src) in [ 'family', 'module' ]", "false"),
    ("scalar_takes_containers", "\tif (type(v) != 'string')\n\t\treturn false;                            // an object or a list is no leaf value",
     "\tif (type(v) != 'string')\n\t\treturn l[0] == 'scalar';                            // an object or a list is no leaf value"),
]

# the same nine behaviours as one-place edits of omng_strip.c (W529), plus four of its own (grammar, escapes); each must be caught
_C_UNKNOWN = ("\tfor (u32 m = d->nd[obj].kid; m; m = d->nd[m].next) {\n\t\tbool kn = false;\n"
              "\t\tfor (u32 k = 0; k < nk; k++) kn |= key_eq(d->s + d->nd[m].koff, d->nd[m].klen, d->nd[m].kesc, keys[k].name, keys[k].nlen);\n"
              "\t\tif (kn || !(%s)) continue;\n\t\tif (sep) sb_putc(c->out, ',');\n\t\tsep = true;\n"
              "\t\tsb_putn(c->out, d->s + d->nd[m].koff, d->nd[m].klen);\n\t\tsb_putc(c->out, ':');\n"
              "\t\tif (d->nd[m].kind >= J_ARR) sb_puts(c->out, \"0\"); else put_tok(c, &d->nd[m]);\n\t}\n")
_C_CLOSE = "\tsb_putc(c->out, '}');\n\tc->inst = was;\n\tarena_rewind(&c->a, mark);\n\treturn 0;\n}\n\n/* -------"   # emit_obj's (emit_map's is not followed by a section rule)
C_MUTANTS = [
    ("keeps_personal", "if (sp->kind == SP_LEAF) return leaf_keeps(sp, own, auth) && type_ok(sp, v);", "if (sp->kind == SP_LEAF) return type_ok(sp, v);"),
    ("keeps_unknown_keys", _C_CLOSE, _C_UNKNOWN % "obj != c->doc.root" + _C_CLOSE),
    ("ignores_defs", "if (name && nl && name[0] == '$') {", "if (0) {"),
    ("no_leaf_type_check", "if (sp->kind == SP_LEAF) return leaf_keeps(sp, own, auth) && type_ok(sp, v);", "if (sp->kind == SP_LEAF) return leaf_keeps(sp, own, auth);"),
    ("keeps_unknown_top_level", _C_CLOSE, _C_UNKNOWN % "obj == c->doc.root" + _C_CLOSE),
    ("lenient_trailing_comma", "if (st == S_KEY_OR_CLOSE && c == '}') { dep--; p++; break; }", "if (c == '}') { dep--; p++; break; }"),
    ("raw_on_error", "if (omng_strip_run(schema, slen, argv[2], doc, dlen, work, need, keep_personal, &out, &on, &err)) die(err);",
     "if (omng_strip_run(schema, slen, argv[2], doc, dlen, work, need, keep_personal, &out, &on, &err)) { put_out(doc, dlen); die(err); }"),
    ("scalar_list_unchecked", "if (!type_ok(sp->item, &c->doc.nd[x])) return false;", "if (0) return false;"),
    ("duplicate_key_first_wins", "\t\t\tlast[k] = m;\n", "\t\t\tif (!last[k]) last[k] = m;\n"),
    ("raw_control_accepted", "if (c < 0x20) return 0;", "if (c == 0) return 0;"),
    ("exponent_int_is_int", "\t\t\ti = j;\n\t\t\tfl = true;\n", "\t\t\ti = j;\n"),
    ("escaped_keys_read_raw", "if (!esc) return tlen - 2 == nlen", "if (1) return tlen - 2 == nlen"),
    ("schema_ref_by_raw_byte", "if (name && nl && name[0] == '$') {", "if (name && nl && d->s[d->nd[x].off + 1] == '$') {"),
    # TASKS #521
    ("secret_kept_with_consent", "\telse if (bytes_eq(cls, cl, \"secret\", 6)) sp->cls = C_SECRET;",
     "\telse if (bytes_eq(cls, cl, \"secret\", 6)) { sp->cls = C_SECRET; sp->diag = c->keep_personal; }"),
    ("secret_kept_always", "\telse if (bytes_eq(cls, cl, \"secret\", 6)) sp->cls = C_SECRET;",
     "\telse if (bytes_eq(cls, cl, \"secret\", 6)) { sp->cls = C_SECRET; sp->diag = 1; }"),
    ("consent_ignored", "else if (bytes_eq(cls, cl, \"personal\", 8)) { sp->diag = c->keep_personal; sp->cls = C_PERSONAL; }",
     "else if (bytes_eq(cls, cl, \"personal\", 8)) { sp->diag = 0; sp->cls = C_PERSONAL; }"),
    ("consent_flag_unparsed", "bool keep_personal = argc == 5 && str_eq(argv[1], \"--keep-personal\");",
     "bool keep_personal = false;"),
    # TASKS #523 (W746): own / map / scalar / bare
    ("own_class_ignored", "\tif (!key_eq(t, tl, esc, \"diagnostic\", 10) && !(c->keep_personal && key_eq(t, tl, esc, \"personal\", 8))) return false;\n", ""),
    ("own_secret_ignored", "\treturn !s || d->nd[s].kind == J_FALSE;\n", "\treturn true;\n"),
    ("own_leaf_as_diagnostic", "static bool leaf_keeps(const struct spec *l, bool own, bool auth) { return l->cls == C_OWN ? own : l->cls == C_AUTH ? auth : l->diag; }",
     "static bool leaf_keeps(const struct spec *l, bool own, bool auth) { (void)own; return l->cls == C_OWN ? true : l->cls == C_AUTH ? auth : l->diag; }"),
    ("map_keys_unchecked", "\t\tif (!(is_digit(ch) || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_' || ch == '.' || ch == '-')) return NULL;\n", ""),
    ("map_first_value_wins", "\t\tfor (u32 j = i + 1; j < n; j++) if (kn[j] && bytes_eq(kn[i], kl[i], kn[j], kl[j])) last = node[j];\n", ""),
    ("map_key_raw_token", "\t\tsb_putc(c->out, '\"');\n\t\tsb_putn(c->out, kn[i], kl[i]);\n\t\tsb_puts(c->out, \"\\\":\");",
     "\t\tsb_putn(c->out, d->s + d->nd[node[i]].koff, d->nd[node[i]].klen);\n\t\tsb_putc(c->out, ':');"),
    ("bare_ignored", "\t\t\tif (bytes_eq(nm, nl, tool, tl)) bare = true;\n", ""),
    ("scalar_is_str_only", "\tcase J_INT: return l->base == B_INT || l->base == B_NUM || l->base == B_SCALAR;",
     "\tcase J_INT: return l->base == B_INT || l->base == B_NUM;"),
    ("own_without_class_accepted", "\t\tif (own && !cls_ok) {", "\t\tif (0) {"),
    # W1334 part G1b: authored
    ("authored_ignored", "l->cls == C_AUTH ? auth : l->diag; }", "l->cls == C_AUTH ? true : l->diag; }"),
    ("authored_installed_ignored", "\tif (ip && installed(c, obj, ip, ipl)) c->inst = true;\n", ""),
    ("authored_source_ignored", "\treturn key_eq(t, d->nd[s].len, d->nd[s].esc, \"family\", 6) || key_eq(t, d->nd[s].len, d->nd[s].esc, \"module\", 6);",
     "\treturn false;"),
]


# ------------------------------------------------------------------ documents
def dumps(d):
    return (json.dumps(d) + "\n").encode("latin1")


def plant_all(doc, tool):
    """a marker in every personal field, another in every secret field, and an unknown key (holding the marker) in every
    object of the document"""
    n = 0
    for p in sc.field_paths(tool, "personal"):
        n += sc._set_all(doc, p, lambda old: MARKN if isinstance(old, int) and not isinstance(old, bool) else MARK)
    for p in sc.field_paths(tool, "secret"):
        n += sc._set_all(doc, p, lambda old: SMARK)
    # TASKS #523: an `own` value is personal when its OBJECT says so — every such object classed personal, its values marked
    for par, _, p in sc._own_parents(tool):
        sc._set_all(doc, par, lambda o: (o.__setitem__("class", "personal"), o.pop("secret", None), o)[2] if isinstance(o, dict) else o)
        n += sc._set_all(doc, p, lambda old: MARK)

    def walk(v):
        if isinstance(v, dict):
            for x in list(v.values()):
                walk(x)
            v["zz_unknown"] = MARK
        elif isinstance(v, list):
            for x in v:
                walk(x)
    walk(doc if tool in sc.BARE else doc[tool])
    doc["zz_top"] = {"serial": MARK}
    return n


def own_secret_doc(tool):
    """the schema-built document with every object holding own leaves marked "secret": true (class diagnostic) and SMARK in
    every own value: gone in both modes; (doc, n)"""
    return sc._own_variant(sc.synthetic_doc(tool), tool, "diagnostic", True, SMARK)


def full_events():
    """events.json with every ring full (the size bound's shape, STATUS_SCHEMA.md §9) and a personal ident per entry"""
    d = sc.synthetic_doc("ngd_events")
    s = d["ngd_events"]
    for key, n in (("timeline", 32), ("ploam", 48), ("alarms", 32), ("link", 32), ("optic_states", 8)):
        s[key] = [json.loads(json.dumps(s[key][0])) for _ in range(n)]
    for i, e in enumerate(s["ploam"]):
        e["ident"] = "SYNT%08X" % i if i % 2 else None
        e["info"] = "alloc=%d type=1 target=self" % (1024 + i)
        e["secret"] = i % 3 == 0
        e["credential"] = {"secret": True, "kind": "password", "hex": SMARK.encode().hex(), "text": SMARK} if i % 3 == 0 else None
    return d


def text_with(base, old, new):
    t = json.dumps(base)
    assert t.count(old) == 1, "fixture anchor %r x%d" % (old, t.count(old))
    return (t.replace(old, new) + "\n").encode("latin1")


def edge_cases():
    """(name, tool, bytes, want 'ok'|'refuse', forbidden substrings of the output)"""
    mon, sfp = sc.synthetic_doc("monitor"), sc.synthetic_doc("sfp_i2c")
    ngd, ev = sc.synthetic_doc("omci_ngd"), sc.synthetic_doc("ngd_events")
    ost = sc.synthetic_doc("omci_stats")       # the $dir / $me shared objects (W1224: ngd.json's copy of them is gone)
    M = '"%s"' % MARK
    c = []
    def ok(name, tool, data, forbid=(MARK,)):
        c.append((name, tool, data, "ok", forbid))
    def mod(d, fn):
        d = json.loads(json.dumps(d))
        fn(d)
        return d
    ok("wrong_shape_object_in_int", "monitor", dumps(mod(mon, lambda d: d["monitor"].__setitem__("tick", {"sn": MARK}))))
    ok("string_in_int", "monitor", dumps(mod(mon, lambda d: d["monitor"].__setitem__("tick", MARK))))
    ok("float_in_int", "monitor", dumps(mod(mon, lambda d: d["monitor"].__setitem__("tick", 1.5))))
    ok("bool_in_int", "monitor", dumps(mod(mon, lambda d: d["monitor"].__setitem__("tick", True))))
    ok("list_in_str", "monitor", dumps(mod(mon, lambda d: d["monitor"].__setitem__("last_action", [MARK]))))
    ok("null_in_non_nullable_leaf", "monitor", dumps(mod(mon, lambda d: d["monitor"].__setitem__("tick", None))))
    ok("int_in_num", "sfp_i2c", dumps(mod(sfp, lambda d: d["sfp_i2c"]["ddm"].__setitem__("temp_c", 23))))
    ok("scalar_list_bad_element", "sfp_i2c", dumps(mod(sfp, lambda d: d["sfp_i2c"].__setitem__("eeprom_addr", [80, MARK]))))
    ok("scalar_list_wrong_length", "sfp_i2c", dumps(mod(sfp, lambda d: d["sfp_i2c"].__setitem__("eeprom_addr", [80, 81, 82]))))
    ok("scalar_list_object_element", "sfp_i2c", dumps(mod(sfp, lambda d: d["sfp_i2c"]["ddm"].__setitem__("raw", [1, 2, {"x": MARK}, 4, 5]))))
    ok("object_list_mixed_items", "sfp_i2c", dumps(mod(sfp, lambda d: d["sfp_i2c"].__setitem__("host_commands", [
        {"byte": 1, "value": 2, "action": "a", "at": 3, "zz": MARK}, MARK, None, 5, [MARK], {"byte": "x", "at": 7}]))))
    ok("list_spec_given_object", "sfp_i2c", dumps(mod(sfp, lambda d: d["sfp_i2c"].__setitem__("host_commands", {"a": MARK}))))
    ok("null_section", "monitor", dumps(mod(mon, lambda d: d.__setitem__("monitor", None))))
    ok("section_is_string", "monitor", dumps(mod(mon, lambda d: d.__setitem__("monitor", MARK))))
    ok("non_nullable_object_null", "monitor", dumps(mod(mon, lambda d: d["monitor"].__setitem__("ploam", None))))
    ok("nullable_objects_null", "sfp_i2c", dumps(mod(sfp, lambda d: [d["sfp_i2c"].__setitem__(k, None) for k in ("identity", "ddm", "tod", "a2_110")])))
    ok("empty_containers", "sfp_i2c", dumps(mod(sfp, lambda d: (d["sfp_i2c"].__setitem__("host_commands", []), d["sfp_i2c"].__setitem__("policy", {})))))
    ok("empty_section", "monitor", dumps(mod(mon, lambda d: d.__setitem__("monitor", {}))))
    ok("duplicate_keys", "monitor", text_with(mon, '"tick": 7,', '"tick": 1, "olt_vendor": %s, "tick": 2, "pid": 3,' % M))
    ok("duplicate_key_wrong_type_last", "monitor", text_with(mon, '"pid": 1,', '"pid": 1, "pid": %s,' % M))
    ok("escaped_keys", "monitor", text_with(mon, '"tick": 7,', '"\\u0074ick": 5, "ti\\u0063k": 6, "olt_vendo\\u0072": %s, "t\\/ick": 1,' % M))
    ok("escaped_envelope_key", "monitor", text_with(mon, '"pid": 1,', '"\\u0070id": 9,'))
    ok("non_ascii_keys", "monitor", text_with(mon, '"tick": 7,', '"t\xe9ck": %s, "\\u00e9": 1, "\xe9": 2, "\xc3\xa9": %s, "tick\\u0000": %s,' % (M, M, M)))
    ok("unicode_values", "monitor", text_with(mon, '"last_action": "syn"',
       '"last_action": "\\u00e9\\ud83d\\ude00 \\n\\t\\"\\\\\\/ \\b\\f\\r \\ud800"'))
    ok("raw_high_bytes_in_values", "monitor", text_with(mon, '"last_action": "syn"', '"last_action": "raw \xc3\xa9 \xe9 \xff \x7f"'))
    ok("numbers", "sfp_i2c", text_with(sfp, '"temp_c": 1.5, "vcc_v": 1.5, "bias_ma": 1.5, "tx_mw": 1.5, "rx_mw": 1.5',
       '"temp_c": 123.456789012345, "vcc_v": 1E2, "bias_ma": -0.0, "tx_mw": 1e999, "rx_mw": 0.1'))
    ok("nan_infinity", "sfp_i2c", text_with(sfp, '"temp_c": 1.5, "vcc_v": 1.5, "bias_ma": 1.5',
       '"temp_c": NaN, "vcc_v": Infinity, "bias_ma": -Infinity'))
    ok("nan_in_int", "monitor", text_with(mon, '"tick": 7', '"tick": NaN'))
    ok("big_and_negative_ints", "monitor", text_with(mon, '"tick": 7, "ploam": {"state": 7, "previous": 7}',
       '"tick": 1180591620717411303424, "ploam": {"state": -0, "previous": -9223372036854775809}'))
    ok("exponent_int_is_float", "monitor", text_with(mon, '"tick": 7', '"tick": 7e0'))
    ok("whitespace_layout", "monitor", json.dumps(mon, indent="\t").replace("\n", "\r\n").encode("latin1") + b"\r\n \t")
    ok("no_trailing_newline", "monitor", json.dumps(mon).encode("latin1"))
    ok("nullable_marker_key", "monitor", text_with(mon, '"kmsg": {', '"kmsg": {"__nullable__": true, '))
    ok("nullable_marker_top", "monitor", text_with(mon, '"pid": 1,', '"pid": 1, "__nullable__": %s,' % M))
    ok("reordered_top_level", "monitor", dumps({"pid": 1, "monitor": mon["monitor"], "zz": MARK, "updated_s": 0,
                                                "schema": "omci-ng/1", "uptime_s": 0, "tool": "monitor", "version": "v"}))
    ok("envelope_wrong_types", "monitor", dumps(mod(mon, lambda d: (d.__setitem__("schema", 1), d.__setitem__("version", None),
                                                                    d.__setitem__("uptime_s", MARK), d.__setitem__("pid", True)))))
    ok("other_tools_section", "monitor", dumps(mod(mon, lambda d: d.__setitem__("sfp_i2c", {"identity": {"vendor_sn": MARK}}))))
    ok("deep_unknown_nesting", "monitor", dumps(mod(mon, lambda d: d["monitor"].__setitem__("zz", json.loads("[" * 60 + M + "]" * 60)))))
    ok("defs_wrong_shapes", "omci_stats", dumps(mod(ost, lambda d: (
        d["omci_stats"]["me"].__setitem__("2", {"create": MARK, "delete": 1, "zz": MARK}),
        d["omci_stats"]["down"].__setitem__("actions", [1, 2, MARK]),
        d["omci_stats"].__setitem__("up", [MARK]),
        d["omci_stats"]["me"].__setitem__("999", {"create": 1})))))
    ok("ploam_ident_forms", "ngd_events", dumps(mod(ev, lambda d: d["ngd_events"].__setitem__("ploam", [
        dict(d["ngd_events"]["ploam"][0], ident=MARK), dict(d["ngd_events"]["ploam"][0], ident=None),
        dict(d["ngd_events"]["ploam"][0], ident=MARKN), {"ident": MARK}]))))
    ok("tool_field_mismatch", "sfp_i2c", dumps(mod(sfp, lambda d: d.__setitem__("tool", "monitor"))))
    # TASKS #521: a credential object of every shape goes (its secret leaves), in both modes
    sec = lambda d: d["ngd_events"].__setitem__("ploam", [
        dict(d["ngd_events"]["ploam"][0], secret=True, credential={"secret": True, "kind": "key", "hex": SMARK, "text": SMARK}),
        dict(d["ngd_events"]["ploam"][0], credential=None),
        dict(d["ngd_events"]["ploam"][0], credential={"secret": True, "kind": "password", "hex": {"x": SMARK}, "text": [SMARK],
                                                      "zz": SMARK}),
        dict(d["ngd_events"]["ploam"][0], credential=SMARK),
        dict(d["ngd_events"]["ploam"][0], credential={"hex": None, "text": None})])
    for pre in ("", KEEP):
        c.append(("ploam_credential_forms" + ("_consent" if pre else ""), pre + "ngd_events", dumps(mod(ev, sec)), "ok",
                  (SMARK,) if pre else (MARK, SMARK)))
    # D12 "Keep structure" (2026-10-01): a no-consent strip KEEPS the provider's structure (Alloc-ID, GEM port id) and
    # DROPS identity (the GPON serial, the OLT-G equipment id) — pinned through every stripper
    qh = sc.synthetic_doc("qos_hw")
    qh["qos_hw"]["tconts"][0]["alloc_id"] = 4111
    qh["qos_hw"]["gem_ports"][0]["id"] = 4222
    ok("d12_structure_kept", "qos_hw", dumps(qh), ("+4111", "+4222"))
    sd = sc.synthetic_doc("sfp_i2c")
    sd["sfp_i2c"]["identity"]["gpon_sn"] = MARK
    ok("d12_identity_dropped", "sfp_i2c", dumps(sd), (MARK,))
    nd = sc.synthetic_doc("omci_ngd")
    nd["omci_ngd"]["olt"]["equipment_id"] = MARK
    ok("d12_olt_identity_dropped", "omci_ngd", dumps(nd), (MARK,))
    ok("del_and_high_in_key", "monitor", text_with(mon, '"tick": 7,', '"tick\x7f": %s, "tick": 8,' % M))
    c.extend(edge_cases_523(ok, mod))
    c.extend(edge_cases_g1b(mod))

    base = json.dumps(mon)
    def bad(name, data, tool="monitor"):
        c.append((name, tool, data, "refuse", ()))
    tail = base[1:]
    bad("trailing_comma_object", ('{"schema": "omci-ng/1", "zz": 1,}').encode())
    bad("trailing_comma_array", ('{"a": [1, 2,], ' + tail).encode())
    bad("single_quotes", ("{'a': 1, " + tail).encode())
    bad("leading_zero", ('{"a": 01, ' + tail).encode())
    bad("trailing_garbage", (base + " x").encode())
    bad("two_documents", (base + base).encode())
    bad("raw_control_in_string", ('{"a": "x\x01y", ' + tail).encode())
    bad("raw_tab_in_string", ('{"a": "x\ty", ' + tail).encode())
    bad("raw_newline_in_string", ('{"a": "x\ny", ' + tail).encode())
    bad("nul_in_string", b'{"a": "x\x00y", ' + tail.encode())
    bad("nul_after_document", base.encode() + b"\x00")
    bad("empty", b"")
    bad("whitespace_only", b" \n\t")
    bad("top_level_array", b"[]\n")
    bad("top_level_string", b'"monitor"\n')
    bad("top_level_null", b"null\n")
    bad("top_level_number", b"5\n")
    bad("unterminated_string", b'{"a": "x')
    bad("unterminated_object", base[:-1].encode())
    bad("utf8_bom", b"\xef\xbb\xbf" + base.encode())
    bad("bad_escape", ('{"a": "\\x41", ' + tail).encode())
    bad("short_unicode_escape", ('{"a": "\\u12", ' + tail).encode())
    bad("comment", ("// c\n" + base).encode())
    bad("plus_number", ('{"a": +1, ' + tail).encode())
    bad("bare_fraction", ('{"a": .5, ' + tail).encode())
    bad("dot_no_digits", ('{"a": 1., ' + tail).encode())
    bad("exponent_no_digits", ('{"a": 1e, ' + tail).encode())
    bad("minus_alone", ('{"a": -, ' + tail).encode())
    bad("hex_number", ('{"a": 0x10, ' + tail).encode())
    bad("truncated_literal", ('{"a": tru, ' + tail).encode())
    bad("lowercase_nan", ('{"a": nan, ' + tail).encode())
    bad("plus_infinity", ('{"a": +Infinity, ' + tail).encode())
    bad("missing_colon", ('{"a" 1, ' + tail).encode())
    bad("missing_comma", ('{"a": 1 "b": 2, ' + tail).encode())
    bad("leading_comma_object", b'{,"a": 1}')
    bad("leading_comma_array", ('{"a": [,1], ' + tail).encode())
    bad("empty_value", ('{"a": , ' + tail).encode())
    bad("non_string_key", ('{1: 2, ' + tail).encode())
    bad("unquoted_key", ('{a: 2, ' + tail).encode())
    bad("value_where_key", b'{"a": 1, 2}')
    bad("unknown_tool", dumps(mon), tool="nosuch")
    bad("tool_is_envelope_key", dumps(mon), tool="schema")
    return c


def edge_cases_523(ok, mod):
    """TASKS #523 (W746): maps, `own` values, `scalar`, a bare document (service_map.json) — each in both modes where the mode
    matters.
    A forbid entry "+X" means X must be IN the output (check())."""
    out = []
    mib, smap = sc.synthetic_doc("mib"), sc.synthetic_doc("service_map")
    M = '"%s"' % MARK
    def case(name, tool, data, forbid, consent=None):
        out.append((name, tool, data, "ok", forbid))
        if consent is not None:
            out.append((name + "_consent", KEEP + tool, data, "ok", consent))
    def me0(d):
        return d["mib"]["mes"][0]
    def att(d):
        return me0(d)["attrs"]["1"]
    # the value's class, in every spelling: kept only for "diagnostic" (and "personal" with consent)
    for cname, cval, kept_nc, kept_c in (("personal", "personal", False, True), ("diagnostic", "diagnostic", True, True),
                                         ("secret_word", "secret", False, False), ("number", 1, False, False),
                                         ("null", None, False, False), ("capital", "Diagnostic", False, False),
                                         ("list", ["diagnostic"], False, False)):
        d = mod(mib, lambda d: att(d).update({"class": cval, "raw": MARK, "v": MARK, "error": MARK}))
        case("own_class_%s" % cname, "mib", dumps(d), ("+" + MARK,) if kept_nc else (MARK,), ("+" + MARK,) if kept_c else (MARK,))
    d = mod(mib, lambda d: (att(d).pop("class"), att(d).update({"raw": MARK})))
    case("own_class_missing", "mib", dumps(d), (MARK,), (MARK,))
    # the secret member: only absent or false lets an own value through (secret values: SMARK, which check() forbids always)
    for sname, sval, kept in (("true", True, False), ("false", False, True), ("string_true", "true", False), ("one", 1, False),
                              ("null", None, False), ("zero", 0, False), ("string_false", "false", False)):
        d = mod(mib, lambda d: att(d).update({"class": "diagnostic", "secret": sval, "raw": "KEPTVAL" if kept else SMARK}))
        case("own_secret_%s" % sname, "mib", dumps(d), ("+KEPTVAL",) if kept else (), ("+KEPTVAL",) if kept else ())
    # spellings of the class member's TEXT and repeated members (Python: the last value)
    base = mod(mib, lambda d: att(d).update({"raw": MARK}))
    t = json.dumps(base)
    anchor = '"1": {"class": "diagnostic", "secret": false, "raw": %s' % M
    assert t.count(anchor) == 1, anchor
    for name, rep_, kept in (("escaped_diagnostic", '"1": {"class": "\\u0064iagnostic", "secret": false, "raw": %s' % M, True),
                             ("class_dup_last_personal", '"1": {"class": "diagnostic", "class": "personal", "secret": false, "raw": %s' % M, False),
                             ("class_dup_last_diag", '"1": {"class": "personal", "class": "diagnostic", "secret": false, "raw": %s' % M, True),
                             ("secret_dup_last_true", '"1": {"class": "diagnostic", "secret": false, "secret": true, "raw": %s' % M, False),
                             ("secret_dup_last_false", '"1": {"class": "diagnostic", "secret": true, "secret": false, "raw": %s' % M, True),
                             ("escaped_secret_key", '"1": {"class": "diagnostic", "\\u0073ecret": true, "raw": %s' % M, False)):
        out.append(("own_" + name, "mib", (t.replace(anchor, rep_) + "\n").encode("latin1"), "ok", ("+" + MARK,) if kept else (MARK,)))
    # an own value of the wrong shape (an object, a list) is dropped; `v` takes any scalar; rows: a list of strings
    d = mod(mib, lambda d: att(d).update({"raw": {"x": MARK}, "v": [MARK], "rows": [1, MARK], "error": None}))
    case("own_wrong_shapes", "mib", dumps(d), (MARK,))
    d = mod(mib, lambda d: att(d).update({"v": 12345678, "rows": ["ab", "c7d"]}))
    case("own_scalar_int_and_rows", "mib", dumps(d), ("+12345678", '+"c7d"'))
    d = mod(mib, lambda d: att(d).update({"v": True}))
    case("own_scalar_bool", "mib", dumps(d), ())
    d = mod(mib, lambda d: att(d).update({"v": 1.5e300}))
    case("own_scalar_float", "mib", dumps(d), ())
    d = mod(mib, lambda d: att(d).update({"v": None, "raw": None}))
    case("own_scalar_null", "mib", dumps(d), ())
    # the history line's text and the template diff take their own object's class too
    d = mod(mib, lambda d: (me0(d)["history"][0]["attrs"][0].update({"class": "personal", "text": MARK}),
                            me0(d)["template"]["diff"]["1"].update({"class": "personal", "raw": MARK})))
    case("own_history_and_diff_personal", "mib", dumps(d), (MARK,), ("+" + MARK,))
    # maps: a key that is not [A-Za-z0-9_.-]{1,64} drops its member; escaped keys decode; a repeated key: first place, last value
    t = json.dumps(mib)
    a2 = '"attrs": {"1": {"class": '          # mes[0]'s attribute map (secret_rule.attrs is a map too: not that one)
    assert t.count(a2) >= 1
    def mapcase(name, extra, forbid):
        out.append(("map_" + name, "mib", (t.replace(a2, '"attrs": {' + extra + a2[10:], 1) + "\n").encode("latin1"), "ok", forbid))
    dg = '{"class": "diagnostic", "raw": %s}'
    mapcase("bad_keys", ('"a b": %s, "": %s, "x\\u00e9": %s, "%s": %s, "q\\"": %s, "x\xe9": %s, ' %
                         (dg % M, dg % M, dg % M, "k" * 65, dg % M, dg % M, dg % M)), (MARK,))
    mapcase("escaped_ident", '"\\u0039": %s, "a\\/b": %s, ' % (dg % '"ESC9"', dg % M), (MARK, "+ESC9", '+"9"'))
    mapcase("dup_keys", '"7": %s, "7": %s, ' % (dg % M, dg % '"DUP7"'), (MARK, "+DUP7"))
    mapcase("dup_keys_escaped", '"7": %s, "\\u0037": %s, ' % (dg % M, dg % '"DUP7E"'), (MARK, "+DUP7E"))
    mapcase("dunder_keys", '"__nullable__": %s, "__optional__": 5, ' % (dg % '"DUNDER"'), ("+DUNDER",))
    mapcase("max_key", '"%s": %s, ' % ("k" * 64, dg % '"MAXKEY"'), ("+MAXKEY",))
    d = mod(mib, lambda d: me0(d).__setitem__("attrs", [{"class": "diagnostic", "raw": MARK}]))
    case("map_given_list", "mib", dumps(d), (MARK,))
    d = mod(mib, lambda d: d["mib"]["secret_rule"].__setitem__("attrs", {"256": [3, MARK], "257": [1, 2], "x y": [9]}))
    case("map_of_int_lists", "mib", dumps(d), (MARK, "x y"))
    d = mod(mib, lambda d: d["mib"]["classes"].__setitem__("9", MARK))
    case("map_value_wrong_shape", "mib", dumps(d), (MARK,))
    # a bare document (service_map.json, written whole by omcid — no envelope): an envelope key is an unknown key there;
    # a personal value (a service's IP host MAC) goes without consent; a non-object is refused
    d = mod(smap, lambda d: (d.update({"schema": "omci-ng/1", "uptime_s": 3}), d["services"][0]["ip_host"].update({"mac": MARK})))
    case("bare_doc", "service_map", dumps(d), (MARK, '"schema"', '"uptime_s"'), ('"schema"', '"uptime_s"', "+" + MARK))
    d = mod(smap, lambda d: d.__setitem__("v", "1"))
    case("bare_doc_version_str", "service_map", dumps(d), ('"v":"1"', '"v": "1"'))
    case("bare_doc_envelope_doc", "service_map", dumps(sc.synthetic_doc("monitor")), ("tick",))
    case("bare_doc_null_sections", "service_map", dumps(mod(smap, lambda d: d.update({"router_point": None, "lan": None,
                                                                                        "untagged": None, "service_check": None}))), ())
    # a service that reaches nothing yet: its null members are nullable in the schema, so every stripper KEEPS them (a no-consent
    # report still says "this service has no ANI side / no IP host")
    def unreached(d):
        d["services"][0].update({"bridge": None, "ani": None, "igmp": None, "traffic": None, "router": None, "ip_host": None,
                                 "decision": None, "reason": None})
    nulls = tuple("+" + k for k in ('"bridge"', '"ani"', '"igmp"', '"traffic"', '"router"', '"ip_host"', '"decision"',
                                    '"reason"'))
    case("bare_doc_unreached_service", "service_map", dumps(mod(smap, unreached)), nulls, nulls)
    out.append(("bare_doc_array", "service_map", b"[1]\n", "refuse", ()))
    out.append(("bare_doc_not_json", "service_map", b'{"v": 1,}\n', "refuse", ()))
    return out


def edge_cases_g1b(mod):
    """W1334 part G1b (W1432 §8): the class `authored` — a model document's text, personal where the document says its model is
    installed (persona's base.local; a library entry's installed), but the family's / the module's words (source) under it"""
    out = []
    per, lib = sc.synthetic_doc("persona"), sc.synthetic_doc("library")
    def case(name, tool, data, forbid, consent):
        out.append((name, tool, data, "ok", forbid))
        out.append((name + "_consent", KEEP + tool, data, "ok", consent))
    def cells(d, local):
        p = d["persona"]
        p["base"]["local"] = local
        p["oem"] = MARK
        m0 = dict(p["cells"][0]["model"], source="model", words=MARK, inferred=MARK)
        m1 = dict(p["cells"][0]["model"], source="family", words="FAMKEEP", inferred=None)
        m2 = dict(p["cells"][0]["model"], source="module", words="MODKEEP", inferred=None)
        p["cells"] = [dict(p["cells"][0], model=m) for m in (m0, m1, m2)]
    case("authored_installed", "persona", dumps(mod(per, lambda d: cells(d, True))), (MARK, "+FAMKEEP", "+MODKEEP"),
         ("+" + MARK, "+FAMKEEP", "+MODKEEP"))
    case("authored_shipped", "persona", dumps(mod(per, lambda d: cells(d, False))), ("+" + MARK, "+FAMKEEP"), ("+" + MARK,))
    def devs(d, inst):
        e = d["devices"][0]
        d["devices"] = [dict(e, installed=inst, oem=MARK, operators=[MARK]), dict(e, installed=False, oem="SHIPKEEP", operators=["OPKEEP"])]
    case("authored_library_installed", "library", dumps(mod(lib, lambda d: devs(d, True))), (MARK, "+SHIPKEEP", "+OPKEEP"),
         ("+" + MARK, "+SHIPKEEP"))
    case("authored_library_shipped", "library", dumps(mod(lib, lambda d: devs(d, False))), ("+" + MARK,), ("+" + MARK,))
    return out


# ------------------------------------------------------------------ the runner
def reference(tool, data):
    """the expected output object, or None = must refuse (status_check.py --strip-personal [--keep-personal]'s behaviour)"""
    tool, keep = split_mode(tool)
    if tool not in sc.TOOLS:
        return None
    try:
        doc = json.loads(data.decode("latin1"))
    except ValueError:
        return None
    if not isinstance(doc, dict):
        return None
    return sc.strip_personal(doc, tool, keep_personal=keep)


def ordered(text):
    return json.loads(text, object_pairs_hook=lambda pairs: ("{}", pairs))


def same(a, b):
    if type(a) is not type(b):
        return False
    if isinstance(a, float):
        return (math.isnan(a) and math.isnan(b)) or a == b and math.copysign(1, a) == math.copysign(1, b)
    if isinstance(a, tuple):
        return len(a[1]) == len(b[1]) and all(ka == kb and same(va, vb) for (ka, va), (kb, vb) in zip(a[1], b[1]))
    if isinstance(a, list):
        return len(a) == len(b) and all(same(x, y) for x, y in zip(a, b))
    return a == b


class Runner:
    """one stripper: `prefix + [schema, tool, doc]` (prefix = the ucode command + the .uc, or the C binary)"""
    def __init__(self, label, prefix, schema, work):
        self.label, self.prefix, self.schema, self.work = label, prefix, schema, work
        os.makedirs(work, exist_ok=True)

    def run(self, tool, data, idx, schema=None, argv=None):
        path = os.path.join(self.work, "doc%04d.json" % idx)
        if data is not None:
            with open(path, "wb") as f:
                f.write(data)
        t, keep = split_mode(tool)
        args = argv if argv is not None else (["--keep-personal"] if keep else []) + [schema or self.schema, t, path]
        t0 = time.monotonic()
        r = subprocess.run(self.prefix + args, capture_output=True, timeout=120)
        return r.returncode, r.stdout, r.stderr, time.monotonic() - t0


def check(case, res):
    """failure messages for one case ([] = agrees)"""
    name, tool, data, want, forbid = case
    rc, out, err, _ = res
    exp = reference(tool, data)
    msgs = []
    if want is not None and (exp is None) != (want == "refuse"):
        msgs.append("FIXTURE: the reference %s this case, it is declared %r" % ("refuses" if exp is None else "accepts", want))
    if exp is None:
        if rc == 0 or out:
            msgs.append("must refuse (rc != 0, empty stdout): rc=%d, %d bytes on stdout" % (rc, len(out)))
        return msgs
    if rc != 0:
        return msgs + ["rc=%d, the reference strips it (stderr: %s)" % (rc, err.decode("latin1").strip()[:160])]
    txt = out.decode("latin1")
    if not txt.endswith("\n") or txt.count("\n") != 1:
        msgs.append("output is not one line ending in a newline")
    try:
        got = ordered(txt)
    except ValueError as e:
        return msgs + ["output is not JSON: %s" % e]
    if not same(got, ordered(json.dumps(exp))):
        msgs.append("differs from the reference:\n      ucode:  %s\n      python: %s" % (txt.strip()[:400], json.dumps(exp, separators=(",", ":"))[:400]))
    keep = split_mode(tool)[1]
    for f in [f for f in forbid if f.startswith("+")]:  # "+X": X must be IN the output (a field the class keeps)
        if f[1:] not in txt:
            msgs.append("a kept value (%s) is missing from the output" % f[1:])
    for f in [f for f in forbid if not f.startswith("+")]:
        if f in txt or (str(MARKN) in txt and not keep):
            msgs.append("a planted marker (%s) is in the output" % f)
    # in every case, both modes: a secret never survives — except where a FUZZ mutation destroyed the marker itself (W764,
    # fuzz00248 once a tool was added to TOOLS and the seeds moved: `"secret": true` became `"secreclass": …, "secrt": true`),
    # so the value is no longer marked and the reference keeps it too; the agreement check above still compares the two
    if SMARK in txt and not (name.startswith("fuzz") and SMARK in json.dumps(exp)):
        msgs.append("a planted SECRET marker is in the output")
    return msgs


def build_cases(fixtures):
    cases = []
    if fixtures and os.path.isdir(fixtures):
        for t in sc.TOOLS:
            p = os.path.join(fixtures, t, t + ".json")
            if os.path.isfile(p):
                cases.append(("fixture:" + t, t, open(p, "rb").read(), "ok", ()))
    nfix = len(cases)
    for t in sc.TOOLS:
        d = sc.synthetic_doc(t)
        cases.append(("synthetic:" + t, t, dumps(d), "ok", ()))
        n = plant_all(d, t)
        if n == 0 and not sc.field_paths(t, "personal"):
            continue                                 # a tool with no personal field (live, TASKS #498): nothing to plant
        if n == 0:
            raise SystemExit("strip_uc_test: BROKEN PROBE: no personal field planted for %s" % t)
        cases.append(("planted:%s(%d)" % (t, n), t, dumps(d), "ok", (MARK, "zz_unknown", "zz_top")))
    for t in sc.TOOLS:                                   # TASKS #523: own values of a "secret": true object
        if sc._own_parents(t):
            d, n = own_secret_doc(t)
            cases.append(("own_secret:%s(%d)" % (t, n), t, dumps(d), "ok", (SMARK,)))
    fe = full_events()
    cases.append(("full_size:ngd_events(%d B)" % len(dumps(fe)), "ngd_events", dumps(fe), "ok", ("SYNT", SMARK)))
    # the consent mode (--keep-personal): every case so far again — personal kept, secret and unknown keys still go
    for name, tool, data, want, forbid in list(cases):
        cases.append(("consent:" + name, KEEP + tool, data, want, tuple(f for f in forbid if f not in (MARK, "SYNT"))))
    for t in sc.TOOLS:                                   # every fixture document under every OTHER tool's schema
        for name, tool, data, _, _ in list(cases[:nfix]):
            if tool != t:
                cases.append(("%s-as-%s" % (name, t), t, data, "ok", ()))
    cases += edge_cases()
    return cases, nfix


def run_all(runner, cases, jobs, quiet=False):
    fails = 0
    # #512: the cases through tools/test_slots.py — at most --jobs at once, and never more than the machine-wide pool
    results = test_slots.pmap(lambda ic: runner.run(ic[1][1], ic[1][2], ic[0]), list(enumerate(cases)), jobs=jobs, rss_mb=100,
                              label="strip")
    for case, res in zip(cases, results):
        msgs = check(case, res)
        fails += bool(msgs)
        if not quiet:
            print("strip_uc_test: [%s] %s %-44s %s" % (runner.label, "ok  " if not msgs else "FAIL", case[0],
                                                        "(%s)" % ("refused" if res[0] else "%d B" % len(res[1]))))
            for m in msgs:
                print("      " + m)
    return fails, results


# ------------------------------------------------------------------ the C tool's own cases (W529)
def c_schema_cases():
    """(name, schema text): each must be REFUSED by omng_strip (rc != 0, nothing on stdout) — plus the control"""
    base = json.load(open(os.path.join(HERE, "status_schema_v1.json")))
    out = []
    def mod(name, fn):
        d = json.loads(json.dumps(base))
        fn(d)
        out.append((name, (json.dumps(d) + "\n").encode("latin1")))
    def setm(k, v):
        return lambda d: d["tools"]["monitor"].__setitem__(k, v)
    mod("leaf_without_class", lambda d: d["envelope"].__setitem__("pid", "int"))
    mod("leaf_bad_class", lambda d: d["envelope"].__setitem__("pid", "int|credential"))
    mod("leaf_capital_secret", setm("tick", "str|Secret"))
    mod("leaf_bad_type", setm("tick", "float|diagnostic"))
    mod("leaf_double_nullable", setm("tick", "int??|diagnostic"))
    mod("leaf_capital_class", setm("tick", "str?|Personal"))
    mod("undefined_ref", setm("zz", "$nosuchdef"))
    mod("ref_cycle", lambda d: (d.setdefault("defs", {}).__setitem__("zzcycle", {"a": "$zzcycle"}), setm("zz", "$zzcycle")(d)))
    mod("ref_to_ref", lambda d: (d.setdefault("defs", {}).update({"zza": "$zzb", "zzb": "int|diagnostic"}), setm("zz", "$zza")(d)))
    mod("list_without_item", setm("zz", ["list"]))
    mod("spec_is_number", setm("zz", 5))
    mod("spec_is_null", setm("zz", None))
    mod("key_not_printable", setm("té", "int|diagnostic"))
    mod("no_envelope", lambda d: d.pop("envelope"))
    mod("tools_not_object", lambda d: d.__setitem__("tools", []))
    mod("error_in_another_tool", lambda d: d["tools"]["sfp_i2c"].__setitem__("zz", "int|nosuchclass"))
    mod("error_in_envelope_nullable", lambda d: d["envelope"].__setitem__("__nullable__", True))
    # TASKS #523 (W746)
    mod("own_without_class", setm("zz", {"raw": "str|own"}))
    mod("own_class_not_diagnostic", setm("zz", {"raw": "str|own", "class": "str|personal"}))
    mod("own_class_nullable", setm("zz", {"raw": "str|own", "class": "str?|diagnostic"}))
    mod("own_list_without_class", setm("zz", {"rows": ["list", "str|own", None]}))
    mod("map_without_item", setm("zz", ["map"]))
    mod("bare_not_list", lambda d: d.__setitem__("bare", "monitor"))
    mod("bare_unknown_tool", lambda d: d.__setitem__("bare", ["nosuch"]))
    mod("bare_entry_not_string", lambda d: d.__setitem__("bare", [5]))
    mod("leaf_scalar_double_nullable", setm("tick", "scalar??|diagnostic"))
    out.append(("schema_not_json", b'{"envelope": {}, "tools": {},}\n'))
    out.append(("schema_empty_file", b""))
    out.append(("schema_top_level_array", b"[]\n"))
    return out


def c_only_checks(runner, jobs):
    """the C tool's own promises on top of the shared cases; failure messages ([] = all held)"""
    mon = sc.synthetic_doc("monitor")
    good = dumps(mon)
    msgs = []
    def refused(name, res):
        if res[0] == 0 or res[1]:
            msgs.append("%s: must be refused (rc != 0, empty stdout): rc=%d, %d bytes on stdout" % (name, res[0], len(res[1])))
    def equal(name, res, expect):
        if res[0] != 0:
            msgs.append("%s: rc=%d (%s)" % (name, res[0], res[2].decode("latin1").strip()[:160]))
        elif not same(ordered(res[1].decode("latin1")), ordered(json.dumps(expect))):
            msgs.append("%s: differs from the expectation" % name)
    # the schema: the control must pass, every broken form must be refused
    sdir = os.path.join(runner.work, "schemas")
    os.makedirs(sdir, exist_ok=True)
    ctl = os.path.join(sdir, "control.json")
    with open(ctl, "wb") as f:
        f.write((json.dumps(json.load(open(os.path.join(HERE, "status_schema_v1.json")))) + "\n").encode("latin1"))
    equal("schema control (the v1 schema re-serialised)", runner.run("monitor", good, 9000, schema=ctl), sc.strip_personal(mon, "monitor"))
    # the same schema with every key, leaf and $reference spelled with \u escapes (python decodes them; so must the C tool)
    esc = os.path.join(sdir, "escaped.json")
    et = json.dumps(json.load(open(os.path.join(HERE, "status_schema_v1.json"))))
    for old, new in (('"$', '"\\u0024'), ('"monitor"', '"\\u006donitor"'), ('"tick"', '"t\\u0069ck"'),
                     ('"int|diagnostic"', '"int\\u007cdiagnostic"')):
        if old not in et:
            raise SystemExit("strip_uc_test: BROKEN PROBE: the escaped-schema control found no %s to escape" % old)
        et = et.replace(old, new)
    with open(esc, "wb") as f:
        f.write((et + "\n").encode("latin1"))
    m2 = sc.synthetic_doc("omci_ngd")
    equal("schema control, escaped spellings (monitor)", runner.run("monitor", good, 9098, schema=esc), sc.strip_personal(mon, "monitor"))
    equal("schema control, escaped spellings (omci_ngd, $references)", runner.run("omci_ngd", dumps(m2), 9099, schema=esc),
          sc.strip_personal(m2, "omci_ngd"))
    for i, (name, text) in enumerate(c_schema_cases()):
        sp = os.path.join(sdir, "s%02d.json" % i)
        with open(sp, "wb") as f:
            f.write(text)
        refused("schema " + name, runner.run("monitor", good, 9001 + i, schema=sp))
    # arguments and files
    missing = os.path.join(runner.work, "no-such-file.json")
    refused("no arguments", runner.run(None, None, 0, argv=[]))
    refused("two arguments", runner.run(None, None, 0, argv=[runner.schema, "monitor"]))
    refused("four arguments", runner.run(None, None, 0, argv=[runner.schema, "monitor", missing, missing]))
    refused("document missing", runner.run(None, None, 0, argv=[runner.schema, "monitor", missing]))
    refused("schema missing", runner.run("monitor", good, 9100, schema=missing))
    refused("document is a directory", runner.run(None, None, 0, argv=[runner.schema, "monitor", runner.work]))
    # size: over the 1 MiB limit refused; ~900 KB equal to the reference (the work memory is sized from the input)
    big = json.loads(json.dumps(mon))
    big["monitor"]["zz"] = [0] * 300500
    big["zz_top"] = [MARK] * 10
    bt = dumps(big)
    assert 900000 < len(bt) < (1 << 20), len(bt)
    equal("~900 KB document (%d B)" % len(bt), runner.run("monitor", bt, 9101), sc.strip_personal(big, "monitor"))
    over = json.loads(json.dumps(mon))
    over["zz"] = "x" * (1 << 20)
    refused("document over 1 MiB", runner.run("monitor", dumps(over), 9102))
    # nesting 200000 deep under an unknown key: accepted, no recursion (python's own json refuses it: recursion limit)
    deep = json.dumps(mon).replace('"tick": 7,', '"tick": 7, "zz": %s,' % ("[" * 200000 + "]" * 200000), 1)
    equal("nesting 200000 deep under an unknown key", runner.run("monitor", (deep + "\n").encode(), 9103),
          sc.strip_personal(mon, "monitor"))
    return msgs


def identical(uc_results, c_results, cases):
    """cases where both strippers printed a document but not the same bytes"""
    return [c[0] for c, u, x in zip(cases, uc_results, c_results) if u[0] == 0 and x[0] == 0 and u[1] != x[1]]


FUZZ_ALPHABET = b'{}[]:,"\\ \t\n0123456789.eE+-tfnulrsaNIy\x00\x01\x7f\xe9uU/bx'


def fuzz_cases(cases, n, seed=529):
    """n mutated documents (name, tool, bytes, None, ()): the reference decides each outcome"""
    rnd = random.Random(seed)
    seeds = [(c[1] if c[1] in sc.TOOLS else "monitor", c[2]) for c in cases if c[2] and not c[1].startswith(KEEP)]
    out = []
    for i in range(n):
        tool, d = rnd.choice(seeds)
        d = bytearray(d)
        for _ in range(rnd.randint(1, 4)):
            op, at = rnd.random(), rnd.randrange(len(d) + 1)
            if op < 0.3 and d:
                d[min(at, len(d) - 1)] = rnd.choice(FUZZ_ALPHABET)
            elif op < 0.55:
                d[at:at] = bytes([rnd.choice(FUZZ_ALPHABET)])
            elif op < 0.8 and d:
                del d[min(at, len(d) - 1)]
            else:
                j, k = sorted((rnd.randrange(len(d) + 1), rnd.randrange(len(d) + 1)))
                d[at:at] = d[j:k][:40]
        data = bytes(d)
        try:
            reference(tool, data)
        except RecursionError:
            continue
        out.append(("fuzz%05d" % i, tool, data, None, ()))
    return out


def first_failure(runner, cases, jobs):
    """a MUTANT's run: the hand-written cases first (each built to pin a rule), then the producers' fixture documents (each
    under every tool's schema: most of the cases and most of a pass's time), each part smallest first (a stripper's cost is
    its parse), in rounds of `jobs` cases that double up to 4 x `jobs`, until a round holds a failing case — (that case's name,
    the number of cases run), or (None, len(cases)) when no case fails (a mutant NOT caught runs every case). The verdict is run_all's
    (caught = at least one case fails); only the count of failing cases is no longer known."""
    fixture = lambda c: c[0].startswith("fixture:") or c[0].startswith("consent:fixture:")
    order = sorted(range(len(cases)), key=lambda i: (fixture(cases[i]), len(cases[i][2] or b""), i))
    done, step = 0, max(1, jobs)
    while done < len(order):
        part = order[done:done + step]
        res = test_slots.pmap(lambda i: runner.run(cases[i][1], cases[i][2], i), part, jobs=jobs, rss_mb=100, label="strip")
        done += len(part)
        for i, r in zip(part, res):
            if check(cases[i], r):
                return cases[i][0], done
        step = min(step * 2, 4 * max(1, jobs))      # a late catch overshoots by at most one round
    return None, done


def c_mutants(cmd, prefix_extra, cases, schema, work, jobs):
    """build and run each C_MUTANTS entry; returns (survived, broken)"""
    src = open(os.path.join(HERE, "omng_strip.c")).read()
    survived = broken = 0
    for name, anchor, repl in C_MUTANTS:
        if src.count(anchor) != 1:
            print("strip_uc_test: BROKEN PROBE: C mutant %s: anchor found %d times" % (name, src.count(anchor)))
            broken += 1
            continue
        mdir = os.path.join(work, "cmut_" + name)
        os.makedirs(mdir)
        ms, mb = os.path.join(mdir, "omng_strip.c"), os.path.join(mdir, "omng_strip")
        with open(ms, "w") as f:
            f.write(src.replace(anchor, repl))
        r = subprocess.run([w.format(src=ms, out=mb) for w in shlex.split(cmd)], capture_output=True, text=True)
        if r.returncode != 0 or not os.access(mb, os.X_OK):
            print("strip_uc_test: BROKEN PROBE: C mutant %s does not build: %s" % (name, r.stderr.strip()[-300:]))
            broken += 1
            continue
        runner = Runner("C-mut", prefix_extra + [mb], schema, os.path.join(mdir, "run"))
        hit, ran = first_failure(runner, cases, jobs)
        extra = [] if hit else c_only_checks(runner, jobs)      # the C-only checks only when no case caught it
        if hit:
            how = "case %s fails; %d of %d cases run" % (hit, ran, len(cases))
        else:
            how = "no case of %d fails, %d C-only checks fail" % (len(cases), len(extra))
        print("strip_uc_test: C mutant %-26s %s (%s)" % (name, "killed" if hit or extra else "SURVIVED", how))
        survived += not (hit or extra)
    return survived, broken


def lib_batch(label, prefix, ref_runner, cases, schema, work, jobs, seed=891):
    """the library's batch mode (compile once per mode, strip every case in one process, shuffled) against the program's
    own results (ref_runner, run per case): failure messages ([] = byte-identical everywhere)"""
    bdir = os.path.join(work, "batch_" + label.replace(" ", "_").replace("(", "").replace(")", ""))
    os.makedirs(os.path.join(bdir, "out"))
    order = list(range(len(cases)))
    random.Random(seed).shuffle(order)
    lines = []
    for n, ci in enumerate(order):
        name, tool, data = cases[ci][0], cases[ci][1], cases[ci][2]
        t, keep = split_mode(tool)
        dp = os.path.join(bdir, "doc%05d.json" % n)
        with open(dp, "wb") as f:
            f.write(data)
        lines.append("%d %s %s\n" % (1 if keep else 0, t, dp))
    lp = os.path.join(bdir, "list")
    with open(lp, "w") as f:
        f.write("".join(lines))
    r = subprocess.run(prefix + ["--batch", schema, lp, os.path.join(bdir, "out")], capture_output=True, text=True, timeout=1800)
    if r.returncode != 0:
        return ["[%s] batch: rc=%d %s" % (label, r.returncode, r.stderr.strip()[-300:])]
    print("strip_uc_test: [%s] batch: %s" % (label, r.stdout.strip()))
    if "%d document(s), " % len(cases) not in r.stdout or " 0 schema compile" in r.stdout:
        return ["[%s] batch: BROKEN PROBE — it did not report %d documents (%s)" % (label, len(cases), r.stdout.strip())]
    refs = test_slots.pmap(lambda ic: ref_runner.run(ic[1][1], ic[1][2], 70000 + ic[0]), list(enumerate(cases)), jobs=jobs,
                           rss_mb=100, label="strip")
    msgs, same_n, ref_n = [], 0, 0
    for n, ci in enumerate(order):
        rc, out = refs[ci][0], refs[ci][1]
        o, e = os.path.join(bdir, "out", "%d.out" % n), os.path.join(bdir, "out", "%d.err" % n)
        got = open(o, "rb").read() if os.path.exists(o) else None
        if rc == 0 and got != out:
            msgs.append("[%s] batch: %s — %s" % (label, cases[ci][0], "refused, the program strips it" if got is None
                                                  else "output differs from the program's"))
        elif rc != 0 and (got is not None or not os.path.exists(e)):
            msgs.append("[%s] batch: %s — the program refuses it, the library printed %s" % (label, cases[ci][0],
                                                                                            "%d bytes" % len(got) if got is not None else "nothing and no .err"))
        else:
            same_n += rc == 0
            ref_n += rc != 0
    print("strip_uc_test: [%s] batch: %d of %d cases byte-identical to the program (%d stripped, %d refused by both)%s" %
          (label, same_n + ref_n, len(cases), same_n, ref_n, "" if not msgs else ": %d DIFFER" % len(msgs)))
    return msgs


def timing(runners, cases, n, qemu_startup):
    docs = [c for c in cases if c[0].startswith("fixture:") and "-as-" not in c[0] or c[0].startswith("full_size")]
    print("strip_uc_test: timing — %d sequential runs per document and stripper, THIS host (mean / min seconds; the "
          "qemu rows include qemu-mips's start and translation, the unit runs natively)" % n)
    hdr = "  %-34s %7s" % ("document", "bytes") + "".join("  %-19s" % r.label for r in runners)
    print(hdr)
    rows = [("startup (no document)", None, None)] + [(c[0], c[1], c[2]) for c in docs]
    for name, tool, data in rows:
        line = "  %-34s %7s" % (name, "-" if data is None else len(data))
        for r in runners:
            ts = []
            for i in range(n):
                if data is None:
                    argv = qemu_startup.get(r.label)
                    t0 = time.monotonic()
                    subprocess.run(argv, capture_output=True, timeout=120)
                    ts.append(time.monotonic() - t0)
                else:
                    ts.append(r.run(tool, data, 8000)[3])
            line += "  %8.4f / %-8.4f" % (sum(ts) / len(ts), min(ts))
        print(line)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ucode")
    ap.add_argument("--qemu", default="qemu-mips-static")
    ap.add_argument("--root")
    ap.add_argument("--uc", default=os.path.join(HERE, "strip_personal.uc"))
    ap.add_argument("--schema", default=os.path.join(HERE, "status_schema_v1.json"))
    ap.add_argument("--fixtures")
    ap.add_argument("--mutants", action="store_true")
    ap.add_argument("--require", action="store_true")
    ap.add_argument("--c-host")
    ap.add_argument("--c-mips")
    ap.add_argument("--c-lib")
    ap.add_argument("--c-lib-mips")
    ap.add_argument("--c-mutants-cc")
    ap.add_argument("--time", type=int, default=0)
    ap.add_argument("--fuzz", type=int, default=0)
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    a = ap.parse_args()
    qemu = shutil.which(a.qemu)
    uc_argv0, how = None, None
    if a.ucode and os.access(a.ucode, os.X_OK):
        uc_argv0, how = [a.ucode], "host ucode " + a.ucode
    elif a.root and os.access(os.path.join(a.root, "usr/bin/ucode"), os.X_OK) and qemu:
        uc_argv0 = [qemu, "-cpu", "34Kf", "-L", a.root] + qemu_target.args(a.root) + [os.path.join(a.root, "usr/bin/ucode"),
                    "-L", os.path.join(a.root, "usr/lib/ucode/*.so")]
        how = "the target's ucode under %s (%s)" % (a.qemu, a.root)
    c_bins = []
    for label, path, pre in (("C host", a.c_host, []), ("C mips(qemu)", a.c_mips, [qemu, "-cpu", "34Kf"]),
                             ("C lib host", a.c_lib, []), ("C lib mips(qemu)", a.c_lib_mips, [qemu, "-cpu", "34Kf"])):
        if not path:
            continue
        if not os.access(path, os.X_OK) or (pre and not qemu):
            print("strip_uc_test: BROKEN PROBE: %s stripper %s cannot run (not built, or no %s)" % (label, path, a.qemu))
            return 2
        c_bins.append((label, pre + [path]))
    if not uc_argv0 and c_bins and not (a.ucode or a.root):
        print("strip_uc_test: the .uc is not run here (no --ucode, no --root): the C strippers only")
    elif not uc_argv0:
        print("strip_uc_test: %s — no ucode to run (--ucode %s; --root %s with %s). This is NOT a pass for the .uc: build "
              "the image's ucode (package/utils/ucode) or pass --ucode." % ("the .uc is SKIPPED" if c_bins else "SKIPPED",
                                                                          a.ucode, a.root, a.qemu))
        if not c_bins:
            return 2 if a.require else 0
        if a.require:
            return 2
    cases, nfix = build_cases(a.fixtures)
    print("strip_uc_test: %d cases (%d producer fixture documents%s) with %s" %
          (len(cases), nfix, "" if nfix else " — none found: run `make test-status-json` for them",
           ", ".join(([how] if how else []) + [l for l, _ in c_bins])))
    work = tempfile.mkdtemp(prefix="strip_uc_test.")

    def as_shipped(path):            # W657: with OMNG_UCODE_BYTECODE=1, the .uc as the image ships it (bytecode)
        if not ucode_bc.enabled():
            return path
        return os.path.join(ucode_bc.compile_flat({path: 'usr/share/omci-ng/strip_personal.uc'}, a.root or '', 'strip_uc_test'),
                            os.path.basename(path))
    try:
        runners = []
        if uc_argv0:
            runners.append(Runner("ucode(qemu)" if a.root and not a.ucode else "ucode", uc_argv0 + [as_shipped(a.uc)], a.schema,
                                  os.path.join(work, "uc")))
        for i, (label, pre) in enumerate(c_bins):
            runners.append(Runner(label, pre, a.schema, os.path.join(work, "c%d" % i)))
        allres, bad = {}, 0
        for r in runners:
            fails, results = run_all(r, cases, a.jobs)
            allres[r.label] = results
            big = [x[3] for c, x in zip(cases, results) if c[0].startswith("full_size")]
            print("strip_uc_test: [%s] %d of %d cases agree with status_check.strip_personal%s" %
                  (r.label, len(cases) - fails, len(cases), "; full-size events.json stripped in %.3f s" % big[0] if big else ""))
            bad += fails
        first = allres[runners[0].label]
        fixture_errs = sum(1 for c, x in zip(cases, first) if any(m.startswith("FIXTURE") for m in check(c, x)))
        if fixture_errs:
            print("strip_uc_test: BROKEN PROBE: %d case(s) declare an outcome the reference contradicts" % fixture_errs)
            return 2
        # the BYTE reference of every C stripper: the .uc's stdout when it runs, else the C host program's (test-common-strip-uc
        # holds that one to the .uc, test-common-strip-c every other C build to it: the .uc runs once in the behaviour suite)
        bref = runners[0].label if uc_argv0 else ("C host" if "C host" in allres else None)
        for r in runners[1 if uc_argv0 else 0:]:
            msgs = c_only_checks(r, a.jobs)
            print("strip_uc_test: [%s] C-only checks: %s" % (r.label, "all hold" if not msgs else "%d FAIL" % len(msgs)))
            for m in msgs:
                print("      " + m)
            bad += len(msgs)
            if bref and r.label != bref:
                diff = identical(allres[bref], allres[r.label], cases)
                printed = sum(1 for u, x in zip(allres[bref], allres[r.label]) if u[0] == 0 and x[0] == 0)
                print("strip_uc_test: [%s] stdout byte-identical to the %s on %d of %d cases both strip%s" %
                      (r.label, ".uc's" if uc_argv0 else "C host program's", printed - len(diff), printed,
                       "" if not diff else ": DIFFER on " + ", ".join(diff[:8])))
                bad += len(diff)
        if a.fuzz and c_bins:
            fz = fuzz_cases(cases, a.fuzz)
            acc = sum(1 for c in fz if reference(c[1], c[2]) is not None)
            for r in runners[1 if uc_argv0 else 0:]:
                ff, _ = run_all(r, fz, a.jobs, quiet=True)
                print("strip_uc_test: [%s] fuzz: %d of %d mutated documents agree with the reference (it accepts %d, refuses %d)"
                      % (r.label, len(fz) - ff, len(fz), acc, len(fz) - acc))
                if ff:
                    for c, x in zip(fz, run_all(r, fz, a.jobs, quiet=True)[1]):
                        m = check(c, x)
                        if m:
                            print("      %s (%s): %s — input %r" % (c[0], c[1], m[0][:200], c[2][:160]))
                            break
                bad += ff
        libs = [r for r in runners if r.label.startswith("C lib")]
        if libs:
            ref = [r for r in runners if r.label == "C host"]
            if not ref:
                print("strip_uc_test: BROKEN PROBE: --c-lib / --c-lib-mips need --c-host (the batch check compares with the program)")
                return 2
            every = cases + (fuzz_cases(cases, a.fuzz) if a.fuzz else [])
            for r in libs:
                msgs = lib_batch(r.label, r.prefix, ref[0], every, a.schema, work, a.jobs)
                for m in msgs[:12]:
                    print("      " + m)
                bad += len(msgs)
        if bad:
            return 1
        if a.mutants and uc_argv0:
            src = open(a.uc).read()
            survived = broken = 0
            for name, anchor, repl in MUTANTS:
                if src.count(anchor) != 1:
                    print("strip_uc_test: BROKEN PROBE: mutant %s: anchor found %d times" % (name, src.count(anchor)))
                    broken += 1
                    continue
                mp = os.path.join(work, "mutant_%s.uc" % name)
                with open(mp, "w") as f:
                    f.write(src.replace(anchor, repl))
                hit, ran = first_failure(Runner("uc-mut", uc_argv0 + [as_shipped(mp)], a.schema, os.path.join(work, name)), cases,
                                         a.jobs)
                print("strip_uc_test: mutant %-26s %s (%s)" % (name, "killed" if hit else "SURVIVED",
                                                               "case %s fails; %d of %d cases run" % (hit, ran, len(cases)) if hit
                                                               else "no case of %d fails" % len(cases)))
                survived += not hit
            if survived or broken:
                print("strip_uc_test: BROKEN PROBE: %d mutant(s) survived, %d anchor(s) drifted" % (survived, broken))
                return 2
            print("strip_uc_test: all %d mutants killed" % len(MUTANTS))
        if a.c_mutants_cc:
            survived, broken = c_mutants(a.c_mutants_cc, [], cases, a.schema, work, a.jobs)
            if survived or broken:
                print("strip_uc_test: BROKEN PROBE: %d C mutant(s) survived, %d broken (anchor drifted or no build)" % (survived, broken))
                return 2
            print("strip_uc_test: all %d C mutants killed" % len(C_MUTANTS))
        if a.time:
            startup = {}
            for r in runners:
                if r.label.startswith("ucode"):
                    startup[r.label] = r.prefix[:-1] + ["-e", "1"]
                else:
                    startup[r.label] = list(r.prefix)          # no arguments: the usage error, i.e. start + exit
            timing(runners, cases, a.time, startup)
        print("strip_uc_test: PASSED")
        return 0
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
