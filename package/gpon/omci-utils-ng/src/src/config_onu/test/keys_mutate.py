#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""keys_mutate.py --top OMCI_UTILS_NG --work DIR --cc "CC FLAGS" --srcs "SOURCES" --shipped CONFIG_DIR
— the mutants of THE option validator (src/common/gpon_keys.c), the option table (src/common/gpon_keys.h, W1023 / W1280: one row
per option) and its lookups (gpon_keys_table.c: gk_flag, the default) and text (gpon_keys_tsv.c):
each mutant is one needle replaced in a COPY of the file (the tree is never touched), keys_test.c rebuilt against the copy (the
copy's directory first on the include path, the other sources from the tree) and run on the shipped configuration; each must
FAIL it. The control (no mutant) must pass first.
rc 0 every mutant caught · 1 a mutant survived or the control failed · 2 BROKEN PROBE (a needle not exactly once, a build that
fails)."""
import argparse, os, shutil, subprocess, sys

# (label, file under src/common, needle, replacement)
MUTANTS = [
    ("repeat range widened (W1020 O3)", "gpon_keys.h",
     '"gpon.ploam.rogue_msg_repeat_upstream_reset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,\n\t  .kind = GKF_UINT, .lo = 1u, .hi = 3u, .def = "3|",',
     '"gpon.ploam.rogue_msg_repeat_upstream_reset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,\n\t  .kind = GKF_UINT, .hi = 4294967295u, .def = "3|",'),
    ("the bring-up default drifts from the shipped file", "gpon_keys.h",
     '"gpon.ploam.rogue_msg_repeat_device_reset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,\n\t  .kind = GKF_UINT, .lo = 1u, .hi = 3u, .def = "3|",',
     '"gpon.ploam.rogue_msg_repeat_device_reset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,\n\t  .kind = GKF_UINT, .lo = 1u, .hi = 3u, .def = "4|",'),
    ("a row without its kind (uvlan)", "gpon_keys.h",
     '.judge = GKJ_ROUTER, .kind = GKF_UVLAN, .side = GKS_ROUTER,', '.judge = GKJ_ROUTER, .side = GKS_ROUTER,'),
    ("the local intent not asked (W1022 banana)", "gpon_keys.c",
     "\t\tif (rc == 0)\n\t\t\treturn GK_OK;\n", "\t\treturn GK_OK;\n"),
    ("a credential's value in the reason", "gpon_keys.c",
     "refuse(why, cap, key, NULL, co_ploam_error(rc))", "refuse(why, cap, \"x\", value, co_ploam_error(rc))"),
    ("empty is no longer the default", "gpon_keys.c",   # (check_row's: gk_check_items has one of its own)
     "\tif (!value || !*value)\n\t\treturn GK_OK;                       /* empty: the option's default */",
     "\tif (!value)\n\t\treturn GK_OK;"),
    ("a number's range not checked", "gpon_keys.c",
     "\treturn x >= lo && x <= hi;", "\treturn true;"),
    ("the OMCC refusal does not name the stock firmware's 130", "gpon_keys.c",
     "\t\tsnprintf(r, sizeof r, \"not %s (%s)\", fmt, CO_OMCC_STOCK_ELSE);", "\t\t;"),
    ("an enum takes anything", "gpon_keys.c",
     "\t\treturn enum_has(enum_arg(f), value, any_case(f)) ? GK_OK", "\t\treturn true ? GK_OK"),
    # W1036 (R2 #2): the number grammar of the masks / ids omcid reads (gk_num) — octal again, hex gone, no range
    ("gk_num: a leading 0 is octal again (%i's reading)", "omng_prof_rows.c",   # (W1334 §5.6: the grammar is omng_num_parse, the row grammar's)
     "\tif (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {\n\t\tbase = 16;\n\t\ts += 2;\n\t}",
     "\tif (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {\n\t\tbase = 16;\n\t\ts += 2;\n\t} else if (s[0] == '0') {\n\t\tbase = 8;\n\t}"),
    ("gk_num: no hex form", "omng_prof_rows.c",
     "\t\tbase = 16;\n\t\ts += 2;\n", "\t\treturn false;\n"),
    ("GKF_NUM's range not checked", "gpon_keys.c",
     "\t\treturn gk_num(value, &v) && v >= f->lo && v <= f->hi ? GK_OK", "\t\treturn gk_num(value, &v) ? GK_OK"),
    # (W1334 §5.6 part O3: "the IOP mask back to decimal only" went with the option gpon.onu.omci_iop_mask — the mask is the
    # custom profile's item iop_mask=N, read by omng_num_parse: "gk_num: no hex form" below)
    # N5: a netdev's MAC — the form alone again (zero / multicast / broadcast taken: mod_onu_netdev ignores them silently)
    ("a MAC's form alone (zero, group addresses taken)", "gpon_keys.c",
     "\t\tif (mr != OMNG_MAC_ZERO && mr != OMNG_MAC_MULTICAST && mr != OMNG_MAC_BROADCAST)\n\t\t\treturn refuse(why, cap, key, value, r);",
     "\t\tif (mr != OMNG_MAC_ZERO && mr != OMNG_MAC_MULTICAST && mr != OMNG_MAC_BROADCAST)\n\t\t\treturn refuse(why, cap, key, value, r);\n"
     "\t\treturn GK_OK;"),
    ("the A0 field grammar not asked", "gpon_keys.c",
     "\t\treturn rc >= 0 ? GK_OK : refuse(why, cap, key, value, sfp_a0v_error(rc));",
     "\t\treturn GK_OK;"),
    # W1153: gpon.onu.persona — a device name taken without the installed library's list; the list's names not checked; the
    # program's form without the library's devices
    ("a persona name taken without the library's list", "gpon_keys.c",
     "return gk_persona_name_ok(value) && g_pdev_set && enum_has(g_pdev, value, false) ? GK_OK",
     "return gk_persona_name_ok(value) ? GK_OK"),
    ("the persona list's names not checked", "gpon_keys.c",
     "\t\tif (!gk_persona_name_ok(one))\n\t\t\treturn false;\n\t\tp = e ? e + 1 : p + l;\n\t\tif (e && !*p)",
     "\t\tp = e ? e + 1 : p + l;\n\t\tif (e && !*p)"),
    ("the persona form without the library's devices", "gpon_keys.c",
     'case GKF_PERSONA: sb_printf(&sb, "enum:auto|generic%s%s", g_pdev_set && g_pdev[0] ? "|" : "", g_pdev_set ? g_pdev : ""); break;',
     'case GKF_PERSONA: sb_puts(&sb, "enum:auto|generic"); break;'),
    # W1189 (§2 G9): `omcid --library-names` (W1372, W1334 §5.5: the devices alone — a family is no owner's choice), the
    # five row lists
    ("the loader's answer: a line of another shape skipped, the rest kept", "gpon_keys.c",
     "\t\tif (l < 3 || p[1] != ' ' || p[0] != 'd' || l - 2 >= sizeof one)\n\t\t\treturn false;",
     "\t\tif (l < 3 || p[1] != ' ' || p[0] != 'd' || l - 2 >= sizeof one) {\n\t\t\tp = e ? e + 1 : p + l;\n"
     "\t\t\tcontinue;\n\t\t}"),
    ("the loader's answer: a stack's line taken as a device's", "gpon_keys.c",
     "\t\tif (l < 3 || p[1] != ' ' || p[0] != 'd' || l - 2 >= sizeof one)\n\t\t\treturn false;",
     "\t\tif (l < 3 || p[1] != ' ' || (p[0] != 'd' && p[0] != 's') || l - 2 >= sizeof one)\n\t\t\treturn false;"),
    ("a row item not asked to the row grammar", "gpon_keys.c",
     "\t\t\tif (k == -3 ? !gk_ucell_parse(item, &uc, pw, sizeof pw) : k == -2 ? !pcell_item(item, pw, sizeof pw) :\n\t\t\t    !omng_prow_parse((enum omng_prow_kind)k, item, &row, pw, sizeof pw)) {",
     "\t\t\tif (k == -3 ? !gk_ucell_parse(item, &uc, pw, sizeof pw) : k == -2 ? !pcell_item(item, pw, sizeof pw) :\n\t\t\t    0) {"),
    ("a row list's item count not checked", "gpon_keys.c",   # (part O5b: list_walk, the one walk of a list)
     "\tif (n > f->hi) {", "\tif (0) {"),
    ("an empty item (two spaces) taken", "gpon_keys.c",
     "\t\tif (!l) {\n\t\t\t(void)refuse(w, wc, key, value, \"not rows separated by one space (an empty item)\");",
     "\t\tif (0) {\n\t\t\t(void)refuse(w, wc, key, value, \"not rows separated by one space (an empty item)\");"),
    ("a blank at a row list's end taken", "gpon_keys.c",
     " || value[0] == ' ' || value[strlen(value) - 1] == ' ')", ")"),
    ("the row form without its most items", "gpon_keys.c",
     'sb_printf(&sb, "prow:%s:%u", f->arg ? f->arg : "", f->hi);', 'sb_printf(&sb, "prow:%s", f->arg ? f->arg : "");'),
    ("the row form without the grammar's words", "gpon_keys.c",
     "\t\t\tput_words(&sb, w, \"|\");\n", ""),
    ("the answer list takes 64 rows", "gpon_keys.h",
     '.kind = GKF_PROW, .hi = 32u, .arg = "answer",', '.kind = GKF_PROW, .hi = 64u, .arg = "answer",'),
    ("the class list read as attribute rows", "gpon_keys.h",
     '.kind = GKF_PROW, .hi = 32u, .arg = "class",', '.kind = GKF_PROW, .hi = 32u, .arg = "attr",'),
    # W1265 (TASKS #767) / W1280: the row's texts — a row without its side, an identity option called router-side, the TSV escape
    # of a part mark
    ("a row without its side (asc)", "gpon_keys.h",
     '.flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_ROUTER,\n\t  .meaning = GK_T("1 = the serial console',
     '.flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0",\n\t  .meaning = GK_T("1 = the serial console'),
    ("an identity option (GK_OLT) put on the router side", "gpon_keys.h",
     '.kind = GKF_ENUM, .lo = 1u, .arg = "pptp|veip", .side = GKS_OLT,', '.kind = GKF_ENUM, .lo = 1u, .arg = "pptp|veip", .side = GKS_ROUTER,'),
    ("a part mark printed raw in the key table", "gpon_keys.c",
     "*s == '\\f' ? \"\\\\f\" : ", ""),
    # W1280 (TASKS #777 R3): THE flag truth rule, the default, the one table's content checks, the key table as text
    ("gk_flag: any non-empty text is on (stock2's [ -n \"$x\" ])", "gpon_keys_table.c",
     "\treturn n == 1 && v[0] == '1';", "\treturn true;"),
    ("gk_flag: blanks kept (' 1' off)", "gpon_keys_table.c",
     "\twhile (n && blank(*v)) { v++; n--; }\n", ""),
    ("gk_flag: absent always off (olt_fw_guard's default lost)", "gpon_keys_table.c",
     "\t\treturn def_has_n(k, \"\", 0) && def_has_n(k, \"1\", 1);", "\t\treturn false;"),
    ("gk_flag: a key that is no flag read as one", "gpon_keys_table.c",
     "\tif (!k || k->kind != GKF_FLAG)\n", "\tif (!k)\n"),
    ("the default value: the first item even when empty", "gpon_keys_table.c",
     "\t\tif (n) {\n\t\t\tif (n >= cap)", "\t\tif (1) {\n\t\t\tif (n >= cap)"),
    ("a flag's default forms hold a word the flag refuses", "gpon_keys.h",
     '.flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_ROUTER,\n\t  .meaning = GK_T("1 = the serial console',
     '.flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0|off", .side = GKS_ROUTER,\n\t  .meaning = GK_T("1 = the serial console'),
    ("a row of the agent's own configuration without GK_OWNER", "gpon_keys.h",
     '\t  .flags = GK_OWNER, .kind = GKF_UINT, .hi = 4294967295u, .side = GKS_MODULE,',
     '\t  .kind = GKF_UINT, .hi = 4294967295u, .side = GKS_MODULE,'),
    ("the key table one column short (no judge)", "gpon_keys_tsv.c",
     'sb_printf(&sb, "\\t%s\\t%s\\t%s", gk_kind_name(k->kind), k->def ? k->def : "-", gk_judge_name(k->judge));',
     'sb_printf(&sb, "\\t%s\\t%s", gk_kind_name(k->kind), k->def ? k->def : "-");'),
    # W1334 §5.6 (step 6): the custom profile's options — the TYPE key by the section's name, each rule of its forms, C2, the
    # step-6 homes, THE COMPARISON behind overrides[], the draft's section keys
    ("a profile section's option not judged by its TYPE key", "gpon_keys_table.c",
     "\tif (opt && (size_t)snprintf(t, sizeof t, \"gpon.@profile.%s\", opt) < sizeof t)",
     "\tif (opt && 0 && (size_t)snprintf(t, sizeof t, \"gpon.@profile.%s\", opt) < sizeof t)"),
    ("a section name of 23 characters taken", "gpon_keys_table.c",
     "\tif (!name || n < 3 || n > 24 ||", "\tif (!name || n < 3 || n > 25 ||"),
    ("a common cell taken in a custom profile (C1)", "gpon_keys.c",
     "\tif (common) {\n\t\tsnprintf(why, cap, \"%s is set on the unit itself", "\tif (0) {\n\t\tsnprintf(why, cap, \"%s is set on the unit itself"),
    ("an empty cell value taken", "gpon_keys.c",
     "\tif (!eq[1]) {\n\t\tsnprintf(why, cap, \"its VALUE is missing", "\tif (0) {\n\t\tsnprintf(why, cap, \"its VALUE is missing"),
    ("a cell's value not checked by its form", "gpon_keys.c",
     "\tif (gk_form_check(coord, form, eq + 1, fw, sizeof fw) != GK_OK) {", "\tif (0) {"),
    ("a cell item of 255 bytes taken", "gpon_keys.h", "#define GK_PCELL_ITEM_MAX 127u", "#define GK_PCELL_ITEM_MAX 255u"),
    ("a COORD / NAME / LAYER.KIND named twice taken", "gpon_keys.c",
     "\t\t\t\t\tdup = !strcmp(ids[j], id);", "\t\t\t\t\tdup = false;"),
    ("the cell form lists the common cells", "gpon_keys.c",
     " || common)\n\t\t\t\tcontinue;", ")\n\t\t\t\tcontinue;"),
    ("a policy WORD not checked", "omng_prof_rows.c",
     "\t\tif (w < 0)\n\t\t\treturn no(why, cap, \"its WORD is not one of that row's words\");\n", ""),
    ("an empty policy WORD's own reason lost", "omng_prof_rows.c",
     "\tif (!eq[1])\n\t\treturn no(why, cap, \"its WORD is missing", "\tif (0)\n\t\treturn no(why, cap, \"its WORD is missing"),
    ("a policy value not a number of its form", "omng_prof_rows.c",
     "\tif (!omng_num_parse(eq + 1, &v) || v < lo || v > hi)", "\tif (!omng_num_parse(eq + 1, &v) && 0)"),
    ("a switch's LAYER takes r683's device", "omng_prof_rows.c",
     'static const char *const LAYER_WORDS[] = { "model", "family", NULL };',
     'static const char *const LAYER_WORDS[] = { "model", "family", "device", NULL };'),
    ("a switch names no cell's row", "omng_prof_rows.c",
     "\t\tif (PROFILE_FIELDS[k].cell && !i--)", "\t\tif (0 && PROFILE_FIELDS[k].cell && !i--)"),
    ("the switches' form without its LAYERs", "gpon_keys.c",
     "\t\t\tput_words(&sb, omng_prow_layer_words(), \"|\");\n", ""),
    ("C2: zero bytes only taken for a common cell's option", "gpon_keys.c",
     "return f->lo && !b[0] ? refuse", "return 0 && !b[0] ? refuse"),
    ("C2 off the six options", "gpon_keys.h",
     '.flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_IDENT, .lo = 1u, .hi = 4u,',
     '.flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_IDENT, .hi = 4u,'),
    # (W1334 §5.6 part O3: no policy row has an option any more — the IOP mask's bits are keyed by the row whose bits they are)
    ("the IOP mask's bits keyed by another row", "gpon_keys_tsv.c",
     "PROFILE_POLICY[PP_IOP_MASK].name, b->bit", "PROFILE_POLICY[PP_CARD_IDENTITY].name, b->bit"),
    # (W1334 §5.6 part O2: "a profile cell's home back to its option" went — no profile row has an option any more)
    ("compare: the bytes do not decide", "gpon_keys.c", "\tif (owner->hex && model->hex)", "\tif (0)"),
    ("compare: a model that states nothing reads as no override", "gpon_keys.c",
     "\tif (!model || (!model->value && !model->hex))\n\t\treturn GK_CMP_DIFFERS;",
     "\tif (!model || (!model->value && !model->hex))\n\t\treturn GK_CMP_NONE;"),
    ("compare: a number by its spelling", "gpon_keys.c",
     "\t\treturn gk_num(a, &x) && gk_num(b, &y) ? x == y : !strcmp(a, b);", "\t\treturn !strcmp(a, b);"),
    ("compare: an identity text by its spelling", "gpon_keys.c", "\t\treturn !memcmp(ba, bb, n);", "\t\treturn !strcmp(a, b);"),
    ("compare: a decimal by its spelling (01 is not 1)", "gpon_keys.c", "\t\twhile (a[0] == '0' && a[1])\n\t\t\ta++;\n", ""),
    ("compare: hex digits by their case", "gpon_keys.c", "\t\treturn hex_text_eq(a, b);", "\t\treturn !strcmp(a, b);"),
    ("the draft takes keys of two sections", "omng_draft.c",
     "\t\t\tif (d->section[0] && strcmp(d->section, sec)) {", "\t\t\tif (0) {"),
    ("the draft sets a section gpon.onu.persona does not name", "omng_draft.c",
     "\tif (!d || !d->section[0] || !strcmp(want, d->section))\n\t\treturn 0;", "\tif (1)\n\t\treturn 0;"),
    # part O5b: THE validator item by item (gk_check_items, the draft's checks[]) — the walk stopping at its first refusal, the
    # later of two items naming one NAME taken there, an item its grammar refuses naming its COORD; W1419 S4: the library's
    # names needed by the key's NAME again (a custom profile's base refused by config_onu key_check)
    ("the item walk stops at the first refusal", "gpon_keys.c",
     "\t\tif (!cb) \\\n\t\t\treturn GK_REFUSED; \\\n", "\t\tif (1) \\\n\t\t\treturn GK_REFUSED; \\\n"),
    ("the item walk takes the later of two items naming one NAME", "gpon_keys.c",
     "\t\t\t\tif (dup) {", "\t\t\t\tif (dup && !cb) {"),
    ("the item walk names the COORD of an item its grammar refuses", "gpon_keys.c",
     "\t\t\t\tLW_REFUSED(p, l);\n\t\t\t} else if (n < ARRAY_LEN(ids)",
     "\t\t\t\tif (gk_list_item_id(f, item, id, sizeof id)) memcpy(ids[nid++], id, sizeof id);\n"
     "\t\t\t\tLW_REFUSED(p, l);\n\t\t\t} else if (n < ARRAY_LEN(ids)"),
    ("the library's names needed by the key's name (W1419 S4)", "gpon_keys.c",
     "\treturn f && f->kind == GKF_PERSONA && value && value[0]",
     "\treturn f && !strcmp(key, \"gpon.onu.persona\") && value && value[0]"),
    # W1334 part O5c (W1422 L5 / L12): ONE grammar per shape option, the reader's
    ("the port type and the VEIP layout read in one case only", "gpon_keys.c",
     "\t\treturn enum_has(enum_arg(f), value, any_case(f)) ? GK_OK", "\t\treturn enum_has(enum_arg(f), value, false) ? GK_OK"),
    ("a case-blind enum's form for a program is the plain enum's", "gpon_keys.c",
     'sb_printf(&sb, "%s:%s", any_case(f) ? "enumi" : "enum",', 'sb_printf(&sb, "%s:%s", "enum",'),
    ("an enumi form judged by its spelling", "gpon_keys.c",
     "\t\t\tt->lo = kl == 5u;   /* (enumi: the words in any case — W1334 part O5c) */", "\t\t\tt->lo = 0;"),
    ("an enumi form compared by its spelling", "gpon_keys.c",
     '\tif (form && c && kl == 5 && !strncmp(form, "enumi", 5)) {   /* W1334 part O5c: the word in any case */',
     '\tif (0) {   /* W1334 part O5c: the word in any case */'),
    ("the word a reader takes is the text as typed", "gpon_keys.c",
     "\tmemcpy(out, w, l);\n\tout[l] = 0;\n\treturn true;", "\tsnprintf(out, cap, \"%s\", value);\n\treturn true;"),
    ("a template name with a blank inside refused again", "gpon_keys.c",
     "\t\tif (!printable(value) || strchr(value, '/') || value[0] == ' '",
     "\t\tif (!printable(value) || strpbrk(value, \"/ \") || value[0] == ' '"),
    ("a template name may be a path", "gpon_keys.c",
     "\t\tif (!printable(value) || strchr(value, '/') || value[0] == ' '", "\t\tif (!printable(value) || value[0] == ' '"),
    ("the template name's bound is not the step's field", "gpon_keys.h",
     ".kind = GKF_FILE, .hi = 71u, .side = GKS_OLT,", ".kind = GKF_FILE, .hi = 64u, .side = GKS_OLT,"),
]


def run(cmd, cwd=None):
    p = subprocess.run(cmd, shell=True, capture_output=True, text=True, cwd=cwd)
    return p.returncode, p.stdout + p.stderr


def one(a, d, f=None, needle=None, repl=None):
    """a tree copy of src/common + keys_test.c under d (keys_test.c's "../../common/gpon_keys.h" and gpon_keys.c's
    "gpon_keys.h" both reach the copy; every other source is the tree's), the needle replaced in the copy of f, built, run on
    the shipped configuration -> (built, rc, output)"""
    common = os.path.join(a.top, "src/common")
    mt = os.path.join(d, "src")
    shutil.copytree(common, os.path.join(mt, "common"), ignore=shutil.ignore_patterns("__pycache__"))
    os.makedirs(os.path.join(mt, "config_onu", "test"))
    shutil.copy(os.path.join(a.top, "src/config_onu/test/keys_test.c"), os.path.join(mt, "config_onu", "test"))
    if f:
        text = open(os.path.join(common, f)).read()
        open(os.path.join(mt, "common", f), "w").write(text.replace(needle, repl))
    srcs = " ".join(os.path.join(mt, "common", os.path.basename(s)) if s.startswith("src/common/") else s for s in a.srcs.split())
    exe = os.path.join(d, "keys_test")
    rc, out = run('%s -I%s -Ilib -o %s %s %s' % (a.cc, os.path.join(mt, "common"), exe,
                                                os.path.join(mt, "config_onu/test/keys_test.c"), srcs), a.top)
    if rc:
        return False, rc, out
    rc, out = run("%s %s" % (exe, a.shipped), a.top)
    return True, rc, out


def main():
    ap = argparse.ArgumentParser()
    for o in ("top", "work", "cc", "srcs", "shipped"):
        ap.add_argument("--" + o, required=True)
    a = ap.parse_args()
    common = os.path.join(a.top, "src/common")
    if os.path.lexists(a.work):
        shutil.rmtree(a.work)
    os.makedirs(a.work)
    built, rc, out = one(a, os.path.join(a.work, "control"))
    if not built:
        print("keys_mutate: BROKEN PROBE: the control does not build:\n%s" % out[-1500:])
        return 2
    if rc != 0:
        print("keys_mutate: the CONTROL failed (rc %d) — no mutant can be judged:\n%s" % (rc, out[-1500:]))
        return 1
    survived = 0
    for i, (label, f, needle, repl) in enumerate(MUTANTS):
        n = open(os.path.join(common, f)).read().count(needle)
        if n != 1:
            print("keys_mutate: BROKEN PROBE: mutant %r: the needle is in %s %d times" % (label, f, n))
            return 2
        built, rc, out = one(a, os.path.join(a.work, "m%02d" % i), f, needle, repl)
        if not built:
            print("keys_mutate: BROKEN PROBE: mutant %r does not build:\n%s" % (label, out[-1200:]))
            return 2
        caught = rc != 0
        print("  mutant %-52s %s" % (label, "caught (%s)" % out.strip().splitlines()[-1] if caught else "SURVIVED"))
        survived += not caught
    print("keys_mutate: %d mutants, %d survived" % (len(MUTANTS), survived))
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
