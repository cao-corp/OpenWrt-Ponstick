/* SPDX-License-Identifier: GPL-2.0-only */
/*@ keys_test.c — THE option validator (src/common/gpon_keys.c gk_check) and the registry's format table (W1023).
 *
 *   keys_test [SHIPPED_CONFIG_DIR [KEY_VECTORS_JSON]]     (the vectors' default: src/common/key_vectors.json, from omci-utils-ng)
 *
 * R  (W1280: ONE row per option, so no check holds tables aligned) every row: once; a kind, a side, a judge class; a meaning
 *    on one line; a form spec for programs (gk_form_spec, W1025: one word); an enum names its values, a flag takes 0|1 or 1
 *    alone; every stored form of its default (def) passes its own validator; a GK_OLT row's side is olt; every row of the
 *    agent's own configuration is GK_OWNER; a credential is judged as one; GKJ_REBOOT only on an action flag; every text clean
 *    (no tab, no CR, no blank at an end, detail parts non-empty); every bit one bit, once, with a word, its sources, a label and
 *    what it does
 * T  gk_tsv_text's escapes, and the key table as text (gk_keys_tsv: the header, one 18-column row per option in the table's
 *    order, one 11-column row per bit; no table when the buffer is too small)
 * F  (W1280) THE flag truth rule gk_flag (1 on; 0, empty, absent, a refused word off; absent ON only where the default counts
 *    absent and 1 alike; never on for a key that is no flag) and the default's lookups gk_def_has / gk_def_value
 * V  per kind: the values a reader takes are accepted, the ones it would refuse are refused, with a plain reason naming the
 *    option — the W1020 / W1022 cases among them (rogue repeat 4, uvlan banana / 99999, a 17th tvlan pair)
 * L  (W1189) the stack option against the installed library's stacks, and `omcid --library-names`' answer read into both lists
 *    (devices and stacks) — or, for any answer it cannot read whole, into none
 * P  (W1189) the five row lists: every item through THE row grammar (src/common/omng_prof_rows.h), one space between items (a C
 *    reader's view of a list), the item count, the form for programs (prow:KIND:MAX[:WORDS]) and the format in words; the
 *    retired gpon.onu.mod_omcid unknown to the registry
 * PS (W1334 §5.6) the custom profile's options: gpon.u_NAME.OPTION judged by its TYPE key's row gpon.@profile.OPTION (the name
 *    alone; a name past 22 characters, upper case, another config: no row), each option's kind, bound and form for programs, its
 *    rules at their edges (cell: COORD=VALUE by the cell's form, never a common cell, never empty, an item of 127 bytes at most;
 *    policy: NAME=WORD of PROFILE_POLICY or iop_mask's number; fact: +LAYER.KIND, model / family; each COORD / NAME / LAYER.KIND
 *    once), the row grammar's POLICY and SWITCH kinds both ways; C2: the six common options refuse zero bytes only
 * C  (W1334 §5.6) THE COMPARISON behind persona.overrides[] on its shared vectors (key_vectors.json "compare")
 * DR (W1334 §5.6) the profile draft's section keys: one section, the one gpon.onu.persona names (the draft's, else the saved)
 * PI (part O5b) THE validator item by item (gk_check_items): beside every V / P / PS case of a list, the walk's verdict and first
 *    refusal are gk_check's; its own cases (the walk going on past a refusal, a refused item naming no COORD, the later of two
 *    refused, the count and a fault of the whole value with no item)
 * NL (W1419 S4) gk_needs_library: every line whose row is of the persona kind (gpon.onu.persona, a custom profile's base), by
 *    the row, never the key's name
 * S  a credential's refusal never carries its value (the PLOAM password)
 * D  (with SHIPPED_CONFIG_DIR = gpon-stack-config's files/etc/config) every option of the shipped configuration that has a row
 *    passes the validator, and the first item of every def of a row of the shipped files is the shipped value (empty = the
 *    file ships the option absent)
 * rc 0 pass · 1 a check failed · 2 usage / a file missing. */
#include "../../common/gpon_keys.h"
#include "../../common/profile_fields.h"
#include "../../common/omng_prof_rows.h"
#include "../../common/omng_draft.h"
#include "json/json.h"
#include "base/base.h"
#include "str/str.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned g_n, g_fail;

static void check(bool c, const char *what)
{
	g_n++;
	if (!c) {
		g_fail++;
		printf("FAIL %s\n", what);
	}
}

static const char *g_fmt;
static const char *get_fmt(void *u, const char *key)
{
	(void)u;
	return !strcmp(key, "gpon.onu.ploam_password_fmt") ? g_fmt : NULL;
}

static int ck(const char *key, const char *value, char *why, size_t cap)
{
	return gk_check(key, value, get_fmt, NULL, why, cap);
}

/* PI (part O5b): THE validator item by item (gpon_keys.c gk_check_items) walks a list option's value as gk_check judges it — the
 * same verdict, the first refusal's words gk_check's own, one report per item of a value it takes. Run beside every accept /
 * refuse of a list option below */
struct itc { unsigned n, bad, items; char first[320]; char rep[8][160]; };
static void itc_cb(void *u, const char *item, size_t len, int v, const char *why)
{
	struct itc *x = u;
	if (x->n < ARRAY_LEN(x->rep))
		snprintf(x->rep[x->n], sizeof x->rep[0], "%.*s|%s", item ? (int)len : 1, item ? item : "-", v == GK_OK ? "ok" : "no");
	x->n++;
	x->items += item != NULL;
	if (v != GK_OK && !x->bad++)
		snprintf(x->first, sizeof x->first, "%s", why ? why : "");
}
static void items_same(const char *key, const char *value, int r, const char *why)
{
	struct itc x;
	char t[700];
	int ri;
	if (!gk_list_max(gk_row(key)) || !value || !*value)
		return;
	memset(&x, 0, sizeof x);
	ri = gk_check_items(key, value, itc_cb, &x);
	snprintf(t, sizeof t, "PI %s = \"%.60s\": the item walk's verdict and first refusal are gk_check's (%d vs %d: %s / %s)", key,
		 value, ri, r, x.first, why);
	check(ri == r && (r == GK_OK ? x.bad == 0 && x.n == gk_list_items(value) : x.bad > 0 && !strcmp(x.first, why)), t);
}

static void accept(const char *key, const char *value)
{
	char why[320], t[512];
	int r = ck(key, value, why, sizeof why);
	snprintf(t, sizeof t, "V %s = \"%s\" accepted (%s)", key, value, why);
	check(r == GK_OK, t);
	items_same(key, value, r, why);
}

static void refuse(const char *key, const char *value, const char *want)
{
	char why[320], t[700];
	int r = ck(key, value, why, sizeof why);
	snprintf(t, sizeof t, "V %s = \"%s\" refused, the reason names the option and \"%s\" (got %d: %s)", key, value,
		 want ? want : "", r, why);
	check(r == GK_REFUSED && !strncmp(why, key, strlen(key)) && (!want || strstr(why, want)), t);
	items_same(key, value, r, why);
}

/* ONE row per option — the content of every row (no table is held aligned with another: there is one) */ /*@ W1280 (TASKS #777 R3) */
static bool text_ok(const char *t)
{
	if (!t)
		return true;
	size_t n = strlen(t);
	return n > 10 && !strchr(t, '\t') && !strchr(t, '\r') && t[0] != ' ' && t[n - 1] != ' ';
}

static bool parts_ok(const char *t)
{
	if (!t)
		return true;
	size_t n = strlen(t);
	return text_ok(t) && t[0] != '\f' && t[n - 1] != '\f' && !strstr(t, "\f\f") && !strstr(t, "\n\f") && !strstr(t, "\f\n");
}

static void registry(void)
{
	char t[512], why[320];
	for (u32 i = 0; i < GPON_KEYS_N; i++) {
		const struct gpon_key *f = &GPON_KEYS[i];
		u32 n = 0;
		for (u32 k = 0; k < GPON_KEYS_N; k++)
			n += !strcmp(GPON_KEYS[k].key, f->key);
		snprintf(t, sizeof t, "R %s: one row (%u)", f->key, n);
		check(n == 1 && gk_row(f->key) == f, t);
		snprintf(t, sizeof t, "R %s: a kind (%s) and a side (%s)", f->key, gk_kind_name(f->kind), gk_side_name(f->side));
		check(strcmp(gk_kind_name(f->kind), "?") != 0 && strcmp(gk_side_name(f->side), "?") != 0, t);
		snprintf(t, sizeof t, "R %s: a judge class (%s)", f->key, gk_judge_name(f->judge));
		check(strcmp(gk_judge_name(f->judge), "?") != 0, t);
		snprintf(t, sizeof t, "R %s: a meaning on one line", f->key);
		check(f->meaning && strlen(f->meaning) > 10 && !strpbrk(f->meaning, "\t\r\n\f"), t);
		{
			char sp[1024];  /* the form a program reads (`config_onu keys`, LuCI's validators) — one per row, no tab */ /*@ W1025 */
			gk_form_spec(f, sp, sizeof sp);
			snprintf(t, sizeof t, "R %s: a form spec for programs (\"%s\")", f->key, sp);
			check(sp[0] && !strchr(sp, '\t') && !strchr(sp, ' '), t);
		}
		if (f->kind == GKF_ENUM) {
			snprintf(t, sizeof t, "R %s: an enum names its values", f->key);
			check(f->arg && *f->arg, t);
		}
		if (f->kind == GKF_FLAG) {
			snprintf(t, sizeof t, "R %s: a flag takes 0|1, or 1 alone", f->key);
			check(!f->arg || !strcmp(f->arg, "1"), t);
		}
		if (f->kind == GKF_IDENT) {
			/*@ W1334 §5.6 C2: an identity text is "never zero bytes only" (lo 1) exactly where it is the option of a common cell */
			bool common = false;
			for (size_t c = 0; c < PROFILE_FIELDS_N; c++)
				common = common || (PROFILE_FIELDS[c].common && PROFILE_FIELDS[c].uci && !strcmp(PROFILE_FIELDS[c].uci, f->key));
			snprintf(t, sizeof t, "R %s: an identity text with lo 1 (C2) exactly when it is a common cell's option (%d / %u)", f->key,
				 common, f->lo);
			check(common == (f->lo == 1u), t);
		}
		if (f->def) {
			/* every stored form of the default passes the option's own validator (an empty item = the option absent); a
			 * flag's default forms are 0, 1 or absent */
			snprintf(t, sizeof t, "R %s: its default forms \"%s\" pass its own validator", f->key, f->def);
			bool ok = f->def[0] != 0;
			for (const char *p = f->def; ok;) {
				size_t l = strcspn(p, "|");
				char it[64];
				snprintf(it, sizeof it, "%.*s", (int)l, p);
				ok = l < sizeof it && gk_check(f->key, it, NULL, NULL, why, sizeof why) == GK_OK &&
				     (f->kind != GKF_FLAG || !it[0] || !strcmp(it, "0") || !strcmp(it, "1"));
				if (!p[l])
					break;
				p += l + 1;
			}
			check(ok, t);
		}
		if (f->flags & GK_OLT) {
			snprintf(t, sizeof t, "R %s: part of what the OLT sees (GK_OLT), so its side is olt", f->key);
			check(f->side == GKS_OLT, t);
		}
		/*@ agent.uc's OWNER_ONLY refuses the agent's own configuration whole: every row of it is the owner's */
		if (!strncmp(f->key, "omci_agent.", 11)) {
			snprintf(t, sizeof t, "R %s: a row of the agent's own configuration is the owner's only (GK_OWNER)", f->key);
			check(f->flags & GK_OWNER, t);
		}
		if (f->judge == GKJ_CREDENTIAL || (f->flags & GK_SECRET)) {
			snprintf(t, sizeof t, "R %s: a credential (judge credential / GK_SECRET) is judged as one and seen by the OLT", f->key);
			check(f->judge == GKJ_CREDENTIAL && f->side == GKS_OLT, t);
		}
		if (f->judge == GKJ_REBOOT) {
			snprintf(t, sizeof t, "R %s: judged by no trial (its effect a reboot): an action flag", f->key);
			check(f->kind == GKF_FLAG && !strcmp(f->effect, "action"), t);
		}
		snprintf(t, sizeof t, "R %s: its detail's parts are texts (no empty part, no tab, no blank at an end)", f->key);
		check(parts_ok(f->detail), t);
		snprintf(t, sizeof t, "R %s: helps / tech (W1461 LR1) are texts or NULL, one part each", f->key);
		check(text_ok(f->helps) && text_ok(f->tech) && !(f->helps && strchr(f->helps, '\f')) && !(f->tech && strchr(f->tech, '\f')), t);
		snprintf(t, sizeof t, "R %s: when / verify / risk / also are texts or NULL (no tab, no blank at an end, no part mark)", f->key);
		check(text_ok(f->when) && text_ok(f->verify) && text_ok(f->risk) && text_ok(f->also) && !(f->when && strchr(f->when, '\f')) &&
		      !(f->verify && strchr(f->verify, '\f')) && !(f->risk && strchr(f->risk, '\f')) && !(f->also && strchr(f->also, '\f')), t);
	}
	/*@ the IOP mask's bits (W1334 step 6, part O3: the policy row iop_mask's own table, GK_IOP_BITS — no option has bits) */
	for (const struct gpon_key_bit *b = GK_IOP_BITS; b->bit; b++) {
		u32 same = 0;
		for (const struct gpon_key_bit *c = GK_IOP_BITS; c->bit; c++)
			same += c->bit == b->bit;
		snprintf(t, sizeof t, "R bit iop_mask 0x%02x: one bit, once", b->bit);
		check(!(b->bit & (b->bit - 1)) && same == 1, t);
		snprintf(t, sizeof t, "R bit iop_mask 0x%02x: a word, its sources, a label and what it does", b->bit);
		check(b->word && *b->word && strspn(b->word, "abcdefghijklmnopqrstuvwxyz0123456789_") == strlen(b->word) && b->src &&
		      *b->src && text_ok(b->label) && b->label && !strchr(b->label, '\f') && text_ok(b->detail) && b->detail, t);
		snprintf(t, sizeof t, "R bit iop_mask 0x%02x: when / verify / risk are texts or NULL", b->bit);
		check(text_ok(b->when) && text_ok(b->verify) && text_ok(b->risk), t);
		snprintf(t, sizeof t, "R bit iop_mask 0x%02x: helps / tech are texts (one part each)", b->bit);
		check(text_ok(b->helps) && text_ok(b->tech) && !(b->helps && strchr(b->helps, '\f')) && !(b->tech && strchr(b->tech, '\f')), t);
	}
	check(gk_check("gpon.onu.omci_psk", "auto", NULL, NULL, why, sizeof why) == GK_OK &&
	      gk_check("gpon.onu.omci_psk", "00112233445566778899aabbccddeeff", NULL, NULL, why, sizeof why) == GK_OK &&
	      (gk_row("gpon.onu.omci_psk")->flags & GK_SECRET),
	      "R omci_psk accepts auto / 128-bit hex and is a credential");
	{
		char long_psk[65];
		memset(long_psk, 'a', 64);
		long_psk[64] = 0;
		check(gk_check("gpon.onu.omci_psk", long_psk, NULL, NULL, why, sizeof why) == GK_REFUSED,
		      "R omci_psk refuses more than 63 bytes");
	}
	check(gk_check("gpon.onu.no_such_option", "1", NULL, NULL, why, sizeof why) == GK_UNKNOWN && strstr(why, "not an option this module knows"),
	      "R an unknown option is UNKNOWN, said");
	check(gk_check("gpon.ploam.ploam_timeout_1", "", NULL, NULL, why, sizeof why) == GK_OK, "R empty = the default: accepted");
	/* the TSV writer: every special character as two characters, "-" for none, nothing when it does not fit */
	{
		char o[64];
		check(gk_tsv_text("a\\b\nc\fd\te\rf", o, sizeof o) == 16 && !strcmp(o, "a\\\\b\\nc\\fd\\te\\rf"),
		      "T gk_tsv_text escapes \\\\ \\n \\f \\t \\r");
		check(gk_tsv_text(NULL, o, sizeof o) == 1 && !strcmp(o, "-") && gk_tsv_text("", o, sizeof o) == 1 && !strcmp(o, "-"),
		      "T gk_tsv_text: none = \"-\"");
		check(gk_tsv_text("abcd", o, 4) == 0 && o[0] == 0 && gk_tsv_text("abc", o, 4) == 3 && gk_tsv_text("ab\n", o, 4) == 0,
		      "T gk_tsv_text: a text that does not fit is not written");
	}
	/*@ the key table as text (gk_keys_tsv: what `config_onu keys` prints): the header, one 25-column row per option in the table's
	 * order (W1461 LR1: the last-resort members after the label), one 16-column row per bit (its key field the cell row whose home the option is: iop_mask), then W1334 §5.5 THE
	 * TABLES — one `group` row per PROFILE_GROUPS row, one `cell` row per attribute cell, shape row and PROFILE_POLICY row, one
	 * `word` row per word of a policy row, one `fact` row per PROFILE_FACTS row a switch may name (`sw`: W1334 §5.5 "The fact
	 * kinds", part O3); a buffer too small is no table */
	{
		static char o[384 * 1024];
		size_t len = 0;
		check(gk_keys_tsv(o, sizeof o, &len) && len == strlen(o) && !strncmp(o, "omng-keys 5\n", 12), "T the key table: its header");
		u32 rows = 0, bits = 0, bad = 0, groups = 0, cells = 0, words = 0, facts = 0, bitkey = 0;
		for (char *l = o + 12, *e; *l; l = e + 1) {
			e = strchr(l, '\n');
			if (!e) { bad++; break; }
			u32 cols = 1;
			for (char *c = l; c < e; c++) cols += *c == '\t';
			if (!strncmp(l, "bit\t", 4)) bits++, bad += cols != 16, bitkey += !strncmp(l, "bit\tiop_mask\t", 13);
			else if (!strncmp(l, "group\t", 6)) groups++, bad += cols != 4;
			else if (!strncmp(l, "cell\t", 5)) cells++, bad += cols != 11;
			else if (!strncmp(l, "word\t", 5)) words++, bad += cols != 4;
			else if (!strncmp(l, "fact\t", 5)) facts++, bad += cols != 4;
			else bad += cols != 25 || rows >= GPON_KEYS_N || strncmp(l, GPON_KEYS[rows].key, strlen(GPON_KEYS[rows].key)) ||
				    l[strlen(GPON_KEYS[rows].key)] != '\t', rows++;
		}
		u32 nb = 0, nc = PP__N, nw = 0, nf = 0;
		for (const struct gpon_key_bit *b = GK_IOP_BITS; b->bit; b++) nb++;
		for (size_t i = 0; i < PROFILE_FACTS_N; i++) nf += PROFILE_FACTS[i].sw;
		for (size_t i = 0; i < PROFILE_FIELDS_N; i++)
			nc += profile_field_tabled(&PROFILE_FIELDS[i]);   /* (a coordinate, a shape, a named row never in a profile: IM1) */
		for (u32 i = 0; i < PP__N; i++) {
			char w[32];
			for (u32 k = 0; profile_list_item(PROFILE_POLICY[i].words, k, w, sizeof w); k++) nw++;
		}
		snprintf(t, sizeof t, "T the key table: %u option rows (%u), %u bit rows (%u, %u keyed iop_mask), %u malformed", rows,
			 GPON_KEYS_N, bits, nb, bitkey, bad);
		check(rows == GPON_KEYS_N && bits == nb && nb && bitkey == nb && !bad, t);
		snprintf(t, sizeof t, "T the identity's tables: %u group rows (%u), %u cell rows (%u), %u word rows (%u), %u fact rows (%u)",
			 groups, (unsigned)PROFILE_GROUPS_N, cells, nc, words, nw, facts, (unsigned)nf);
		check(groups == PROFILE_GROUPS_N && cells == nc && words == nw && nw && facts == nf && nf == 9u, t);
		check(strstr(o, "\ncell\tsw_hash_0\tattribute\t7.0.6\tImage 0 hash\tvalues\thex:16\t0\tprofile\tcell:7.0.6\t") &&
		      strstr(o, "\ncell\tvendor_id\tattribute\t256.1\tVendor ID\tvalues\tident:4:1\t1\tunit\tgpon.onu.vendor_id\t-\n") &&
		      strstr(o, "\ncell\tshape.uni_type\tshape\t-\tUNI type\tports\tenumi:pptp|veip\t0\tunit\tgpon.onu.uni_type\t-\n") &&
		      strstr(o, "\ncell\tunknown_class\tpolicy\t-\tUnknown class\tanswers\tenum:default|4|0\t0\tprofile\tpolicy:unknown_class\t") &&
		      strstr(o, "\ncell\tcreate_unknown_class\tpolicy\t-\tCreate of an unknown class\tanswers\tenum:unknown_class|default|4|0\t0\tprofile\tpolicy:create_unknown_class\t") &&
		      /* r684 part IM1: the IP host's MAC address — a row never in a profile that a page names: no coordinate, its
		       * option's form, store unit, its home the option outside the identity's, its help the option's (none here) */
		      strstr(o, "\ncell\thardware.iphost_mac\tattribute\t-\tIP host MAC address\t-\tmac\t0\tunit\tnetwork.host_dev.macaddr\t-\n") &&
		      strstr(o, "\nword\tunknown_class\t0\tDone, with nothing (result 0)\n") &&
		      strstr(o, "\nword\tunsupported\trefuse\tRefuse\n") && strstr(o, "\nfact\tpolicy\tAnswer policy\t"),
		      "T the identity's tables: a cell's form (its own, else its option's), common, store and home; a policy row's words");
		/*@ W1334 §5.6 (step 6): every row at its step-6 store and home — a profile row's home its item of the custom profile
		 * (cell:COORD, policy:NAME), iop_mask's too since part O3 (its bits are the bit rows keyed by its id, GK_IOP_BITS).
		 * gpon.onu.tm_option and gpon.onu.ident_pad are no rows of the registry any more (W1334 part O2: retired with their
		 * readers; the first-boot cleaner's table lists them for the owner); part O3's nine: RETIRED in rows() */
		check(strstr(o, "\ncell\ttm_option\tattribute\t256.4\tTraffic management option\tvalues\tenum:0|1|2\t0\tprofile\tcell:256.4\t"
			     "The OLT reads this number") &&
		      strstr(o, "\ncell\tunsupported\tpolicy\t-\tWhat the module cannot carry out\tanswers\tenum:default|refuse|success\t0\t"
			     "profile\tpolicy:unsupported\tWhat the module answers") &&
		      strstr(o, "\tprofile\tpolicy:card_identity\tThe OLT reads a hardware version") &&
		      strstr(o, "\tprofile\tpolicy:dying_gasp\tA Dying Gasp tells the OLT") &&
		      strstr(o, "\ncell\tiop_mask\tpolicy\t-\tCompatibility switches\tiop\tnum:0:4294967295\t0\tprofile\tpolicy:iop_mask\t"
			     "One switch per bit") && strstr(o, "\nbit\tiop_mask\t0x01\tmulticast\t") &&
		      !strstr(o, "\tprofile\tgpon.onu.") && strstr(o, "\ngpon.onu.persona\t") /* (the form a registry row has) */ &&
		      !strstr(o, "\ngpon.onu.tm_option\t") && !strstr(o, "\ngpon.onu.ident_pad\t"),
		      "T step 6: a profile row's home is its custom profile item (cell:COORD / policy:NAME), iop_mask's too, its bits keyed "
		      "by its id; a row whose home is no option carries its own help; the two options O2 retired are no registry rows");
		check(!gk_keys_tsv(o, 4096, &len) && len == 0 && o[0] == 0, "T the key table: a buffer too small gives no table");
	}
	/* THE VALIDATOR BY FORM (gk_form_check) — the forms a cell row's `form` has, the hex one new (GKF_HEX) */ /*@ W1334 §5.5 */
	{
		static const struct { const char *form, *v; int want; } C[] = {
			{ "hex:16", "00112233445566778899aabbccddeeff", GK_OK }, { "hex:16", "00112233445566778899AABBCCDDEEFF", GK_OK },
			{ "hex:16", "00112233445566778899aabbccddeef", GK_REFUSED }, { "hex:16", "00112233445566778899aabbccddeeff0", GK_REFUSED },
			{ "hex:16", "00112233445566778899aabbccddeegg", GK_REFUSED }, { "hex:16", "0x112233445566778899aabbccddeeff", GK_REFUSED },
			{ "hex:2", "a0b1", GK_OK }, { "num:0:65535", "340", GK_OK }, { "num:0:65535", "0x154", GK_OK },
			{ "num:0:65535", "65536", GK_REFUSED }, { "enum:0|1", "1", GK_OK }, { "enum:0|1", "2", GK_REFUSED },
			/* enumi — the words in any case; enum stays the spelling */ /*@ W1334 part O5c */
			{ "enumi:pptp|veip", "VEIP", GK_OK }, { "enumi:pptp|veip", "pPtP", GK_OK }, { "enumi:pptp|veip", "veipx", GK_REFUSED },
			{ "enum:pptp|veip", "VEIP", GK_REFUSED },
			{ "ident:25", "CXC 173 3067/1 R1A", GK_OK }, { "ident:4", "ALCLX", GK_REFUSED }, { "uint:1:10", "10", GK_OK },
			{ "omcc", "160", GK_OK }, { "omcc", "159", GK_REFUSED }, { "hex:16", "", GK_OK },
			{ "text:8", "abc", GK_UNKNOWN }, { "hex", "00", GK_UNKNOWN }, { NULL, "00", GK_UNKNOWN },
		};
		char sp[32];
		for (u32 i = 0; i < ARRAY_LEN(C); i++) {
			int r = gk_form_check("cell:7.0.6", C[i].form, C[i].v, why, sizeof why);
			snprintf(t, sizeof t, "V gk_form_check(%s, \"%s\") = %d, want %d (%s)", C[i].form ? C[i].form : "NULL", C[i].v, r,
				 C[i].want, why);
			check(r == C[i].want && (r == GK_OK) == !why[0], t);
		}
		struct gpon_key hk;
		memset(&hk, 0, sizeof hk);
		hk.kind = GKF_HEX;
		hk.hi = 16;
		gk_form_spec(&hk, sp, sizeof sp);
		check(str_eq(sp, "hex:16") && str_eq(gk_kind_name(GKF_HEX), "hex") &&
		      gk_form_check("cell:7.0.6", sp, "zz", why, sizeof why) == GK_REFUSED &&
		      strstr(why, "cell:7.0.6") && strstr(why, "exactly 16 bytes as 32 hex digits"),
		      "V GKF_HEX: its form hex:N, its kind's name, a refusal naming the cell and the form in words");
	}
}

/* THE flag truth rule (gk_flag) and the default (gk_def_has / gk_def_value) */ /*@ W1280 */
static void flags(void)
{
	static const struct { const char *key, *v; bool on; } F[] = {
		{ "gpon.onu.vlandebug", "1", true }, { "gpon.onu.vlandebug", "0", false }, { "gpon.onu.vlandebug", "", false },
		{ "gpon.onu.vlandebug", NULL, false }, { "gpon.onu.vlandebug", " 1 ", true }, { "gpon.onu.vlandebug", "\t1\n", true },
		{ "gpon.onu.vlandebug", "yes", false }, { "gpon.onu.vlandebug", "true", false }, { "gpon.onu.vlandebug", "11", false },
		{ "gpon.onu.vlandebug", "01", false }, { "gpon.onu.vlandebug", "1 1", false },
		{ "gpon.onu.disable_sigstatus", "0", false }, { "gpon.onu.enable_txstatus", "0", false },
		{ "gpon.onu.omci_log_to_console", "0", false }, { "gpon.onu.omci_log_to_console", "1", true },
		/* the default ON when absent (def "|1"): absent and empty on, 0 off, a refused word off */
		{ "gpon.onu.olt_fw_guard", NULL, true }, { "gpon.onu.olt_fw_guard", "", true }, { "gpon.onu.olt_fw_guard", "  ", true },
		{ "gpon.onu.olt_fw_guard", "0", false }, { "gpon.onu.olt_fw_guard", "off", false },
		/* shipped '1', absent = off (def "1": the absent option is no default form) */
		{ "gpon.onu.disable_rx_los_status", "1", true }, { "gpon.onu.disable_rx_los_status", NULL, false },
		{ "gpon.onu.disable_rx_los_status", "0", false },
		/*@ sfp_i2c's two flags: '1' alone (the words true / on / yes it took until W1280 are refused by the form, and off) */
		{ "sfp_eeprom.default.write_protect", "1", true }, { "sfp_eeprom.default.write_protect", "yes", false },
		{ "sfp_eeprom.default.write_protect", "10", false }, { "sfp_eeprom.default.write_protect", " 1", true },
		{ "sfp_eeprom.default.allow_host_boot_env", "1", true }, { "sfp_eeprom.default.allow_host_boot_env", "yes", false },
		{ "sfp_eeprom.default.allow_host_boot_env", "on", false }, { "sfp_eeprom.default.allow_host_boot_env", NULL, false },
		/* not a flag: never on */
		{ "gpon.onu.uni_type", "1", false }, { "gpon.onu.omcc_version", "1", false }, { "gpon.onu.no_such", "1", false },
		{ NULL, "1", false },
	};
	char t[256], dv[64];
	for (u32 i = 0; i < ARRAY_LEN(F); i++) {
		snprintf(t, sizeof t, "F gk_flag(%s, %s%s%s) = %s", F[i].key ? F[i].key : "NULL", F[i].v ? "\"" : "", F[i].v ? F[i].v : "NULL",
			 F[i].v ? "\"" : "", F[i].on ? "on" : "off");
		check(gk_flag(F[i].key, F[i].v) == F[i].on, t);
	}
	const struct gpon_key *k = gk_row("gpon.onu.lan_policer");
	check(k && gk_def_has(k, "0") && gk_def_has(k, NULL) && gk_def_has(k, "") && !gk_def_has(k, "1") && !gk_def_has(k, "00"),
	      "F the default forms of lan_policer: 0 and absent");
	k = gk_row("gpon.onu.disable_rx_los_status");
	check(k && gk_def_has(k, "1") && !gk_def_has(k, NULL), "F the default of disable_rx_los_status: 1, not absent");
	k = gk_row("gpon.onu.uni_type");
	check(k && !k->def && gk_def_has(k, NULL) && !gk_def_has(k, "pptp") && !gk_def_value(k, dv, sizeof dv) && !dv[0],
	      "F an option without a def: absent only, no default value");
	check(gk_def_value(gk_row("gpon.ploam.ploam_timeout_1"), dv, sizeof dv) && !strcmp(dv, "11000"),
	      "F the bring-up default of ploam_timeout_1: 11000");
	check(gk_def_value(gk_row("gpon.onu.olt_fw_guard"), dv, sizeof dv) && !strcmp(dv, "1"),
	      "F the default value of olt_fw_guard (shipped absent): 1");
	check(!gk_def_value(gk_row("gpon.ploam.ploam_timeout_1"), dv, 3) && !dv[0], "F a default value that does not fit: none");
	check(!gk_def_value(NULL, dv, sizeof dv) && !gk_def_has(NULL, NULL), "F no row: no default");
}

/*@ W1189 §2 G9, W1372 (W1334 §5.5): `omcid --library-names` (gk_library_names_set: the devices) — a family is never chosen by name,
 * so no option names one (r683's is gone) and a stack line in the answer is a line of another shape */
static void library(void)
{
	char sp[512];
	check(gk_library_names_set(NULL) == false && !gk_persona_devices(), "L no answer: none known");
	refuse("gpon.onu.persona", "fgw6", NULL);
	gk_form_spec(gk_row("gpon.onu.persona"), sp, sizeof sp);
	check(!strcmp(sp, "enum:auto|generic"), "L no library -> the device form takes auto and generic alone");
	check(gk_library_names_set("d fgw6\nd x_myont\nd zte_f601"), "L the loader's answer: the devices");
	check(gk_persona_devices() && !strcmp(gk_persona_devices(), "fgw6|x_myont|zte_f601"), "L the list, in the loader's order");
	accept("gpon.onu.persona", "x_myont");
	refuse("gpon.onu.persona", "huawei", NULL);
	gk_form_spec(gk_row("gpon.onu.persona"), sp, sizeof sp);
	check(!strcmp(sp, "enum:auto|generic|fgw6|x_myont|zte_f601"), "L the device form names the local profile too");
	check(gk_library_names_set("d fgw6\n") && gk_persona_devices() && !strcmp(gk_persona_devices(), "fgw6"),
	      "L a trailing newline is no line");
	/* a line of another shape (a stack's line included), a name the rule refuses, a list that does not fit: NOTHING kept */
	static const char *const bad[] = { "d fgw6\nx huawei", "d fgw6\ns huawei", "d  fgw6", "dfgw6", "d Fgw6", "s auto",
					   "d fgw6\n\nd cig", "d a_name_of_twenty_five_chr", "d fgw6\r\nd cig", "d fgw6 extra" };
	for (u32 i = 0; i < ARRAY_LEN(bad); i++) {
		char t[160];
		(void)gk_library_names_set("d keep");
		snprintf(t, sizeof t, "L a bad answer (case %u) is refused and the list cleared", i);
		check(!gk_library_names_set(bad[i]) && !gk_persona_devices(), t);
	}
	{
		static char big[GK_LIBRARY_NAMES_MAX * 2];
		strbuf sb;
		sb_init(&sb, big, sizeof big);
		for (u32 i = 0; i < 210; i++)
			sb_printf(&sb, "d dev_%020u\n", i);
		check(sb_ok(&sb) && !gk_library_names_set(big) && !gk_persona_devices(), "L more devices than the list holds: refused");
		sb_init(&sb, big, sizeof big);
		for (u32 i = 0; i < 192; i++)
			sb_printf(&sb, "d dev_%020u\n", i);
		check(sb_ok(&sb) && sb.len <= GK_LIBRARY_NAMES_MAX && gk_library_names_set(big),
		      "L the library's cap (192 devices of 24 characters) fits the list and the answer buffer");
	}
	(void)gk_library_names_set(NULL);
}

static bool prow_eq(const struct omng_prow *a, const struct omng_prow *b)
{
	return a->kind == b->kind && a->on == b->on && a->any_inst == b->any_inst && a->action == b->action &&
	       a->result == b->result && a->attr == b->attr && a->access == b->access && a->word == b->word &&
	       a->scope == b->scope && a->cls == b->cls && a->inst == b->inst;
}

/*@ W1189 §1.3: the custom profile's row lists (GKF_PROW; W1334 §5.6 — and its policy list, GKF_PPOLICY) — every item through THE
 * row grammar (omng_prof_rows.h), the item count, the one-space form of a C reader, the form for programs and the format in words.
 * W1334 §5.6 (part O3): r683's nine options — the five row lists of gpon.onu, the answer and Dying Gasp rules, the card identity,
 * the IOP mask — are no option of the registry */
static void rows(void)
{
	static const struct { const char *key, *kind; unsigned max; } L[] = {
		{ "gpon.u_k.answer", "answer", 32 }, { "gpon.u_k.attr", "attr", 32 }, { "gpon.u_k.class", "class", 32 },
		{ "gpon.u_k.fact", "fact", 16 } };
	static const char *const RETIRED[] = { "gpon.onu.persona_quirk", "gpon.onu.persona_accept", "gpon.onu.persona_fact",
					       "gpon.onu.persona_class", "gpon.onu.persona_attr", "gpon.onu.persona_answer",
					       "gpon.onu.persona_dying_gasp", "gpon.onu.cp_hw_ver_sync", "gpon.onu.omci_iop_mask" };
	const char *f0 = PROFILE_FACTS[0].kind;
	char v[4096], t[256], sp[1024], fm[1024];
	for (u32 i = 0; i < ARRAY_LEN(L); i++) {
		const struct gpon_key *f = gk_row(L[i].key);
		snprintf(t, sizeof t, "P %s: a row list of kind %s, at most %u", L[i].key, L[i].kind, L[i].max);
		check(f && f->kind == GKF_PROW && f->arg && !strcmp(f->arg, L[i].kind) && gk_list_max(f) == L[i].max, t);
		gk_form_spec(f, sp, sizeof sp);
		snprintf(t, sizeof t, "prow:%s:%u", L[i].kind, L[i].max);
		check(!strncmp(sp, t, strlen(t)) && (sp[strlen(t)] == 0 || sp[strlen(t)] == ':'), "P the form is prow:KIND:MAX[:WORDS]");
		gk_format_text(f, fm, sizeof fm);
		snprintf(t, sizeof t, "up to %u items", L[i].max);
		check(strstr(fm, t) != NULL, "P the format in words names the most items");
	}
	for (u32 i = 0; i < ARRAY_LEN(RETIRED); i++) {
		snprintf(t, sizeof t, "P %s: retired (W1334 §5.6) — no row, refused as an option the module does not know", RETIRED[i]);
		check(gk_row(RETIRED[i]) == NULL && gk_check(RETIRED[i], "1", NULL, NULL, fm, sizeof fm) == GK_UNKNOWN, t);
	}
	/* the words a row may name: the form carries the grammar's own tables, '|' separated */
	{
		gk_form_spec(gk_row("gpon.u_k.policy"), sp, sizeof sp);
		check(!strncmp(sp, "ppolicy:16:unknown_class=enum:default|4|0;create_unknown_class=enum:unknown_class|default|4|0;", 94) &&
		      strstr(sp, ";iop_mask=num:0:4294967295;"),
		      "P the policy form lists THE vocabulary's rows (PROFILE_POLICY), each with its words or its form");
		gk_form_spec(gk_row("gpon.u_k.answer"), sp, sizeof sp);
		check(!strcmp(sp, "prow:answer:32:create|delete|set|get|get_next|get_current_data|set_table|test"),
		      "P the answer form lists the eight actions, the ledger's spelling (get_current_data)");
		gk_form_spec(gk_row("gpon.u_k.attr"), sp, sizeof sp);
		check(!strcmp(sp, "prow:attr:32"), "P the attr form: no words");
		gk_form_spec(gk_row("gpon.u_k.class"), sp, sizeof sp);
		check(!strcmp(sp, "prow:class:32"), "P the class form: no words");
	}
	/* one item per kind */
	accept("gpon.u_k.policy", "unknown_class=4");
	accept("gpon.u_k.policy", "unknown_class=default");
	refuse("gpon.u_k.policy", "unknown_class", "the row");
	refuse("gpon.u_k.policy", "no_such_quirk=on", "no_such_quirk=on");
	refuse("gpon.u_k.policy", "cp_version_onu_g=on", "the row");   /*@ W1189 §2 G8: retired with the loader's word */
	accept("gpon.u_k.answer", "257.get=0");
	accept("gpon.u_k.answer", "65535.get_current_data.65535=9");
	accept("gpon.u_k.answer", "171.create.1=6");
	refuse("gpon.u_k.answer", "257.get=8", "the row");
	refuse("gpon.u_k.answer", "65536.get=0", "the row");
	refuse("gpon.u_k.answer", "257.get_current=0", "the row");   /* the loader's old spelling: one vocabulary now */
	refuse("gpon.u_k.answer", "257.mib_upload=0", "the row");
	refuse("gpon.u_k.answer", "257.get.65536=0", "the row");
	refuse("gpon.u_k.answer", "257.get=", "the row");
	/* /MASK — the request's attribute mask, 0x0001-0xffff, only where the request carries one */ /*@ W1208 */
	accept("gpon.u_k.answer", "281.set/0x0080=0");
	accept("gpon.u_k.answer", "256.set.0/0x0400=2");
	refuse("gpon.u_k.answer", "281.set/0x0000=0", "MASK");
	refuse("gpon.u_k.answer", "281.set/0x10000=0", "MASK");
	refuse("gpon.u_k.answer", "281.set/128=0", "MASK");
	refuse("gpon.u_k.answer", "281.create/0x0080=0", "only for a request that carries one");
	accept("gpon.u_k.attr", "84.1=rw");
	accept("gpon.u_k.attr", "84.16=absent");
	refuse("gpon.u_k.attr", "84.17=r", "the row");
	refuse("gpon.u_k.attr", "84.0=r", "the row");
	refuse("gpon.u_k.attr", "84.1=w", "the row");
	accept("gpon.u_k.class", "350=absent");
	accept("gpon.u_k.class", "65535=present");
	refuse("gpon.u_k.class", "350=rw", "the row");
	snprintf(v, sizeof v, "+model.%s", f0);
	accept("gpon.u_k.fact", v);
	snprintf(v, sizeof v, "-family.%s", f0);
	accept("gpon.u_k.fact", v);
	snprintf(v, sizeof v, "+device.%s", f0);
	refuse("gpon.u_k.fact", v, "the row");   /* (r683's scope) */
	refuse("gpon.u_k.fact", "+model.no_such_fact", "the row");
	/* a C reader's view of a list: items joined by ONE space */
	accept("gpon.u_k.policy", "unknown_class=4 absent_instance=5");
	accept("gpon.u_k.answer", "257.get=0 256.set.0=0 7.get=0");
	refuse("gpon.u_k.answer", "257.get=0  7.get=0", "one space (an empty item)");
	refuse("gpon.u_k.answer", " 257.get=0", "one space");
	refuse("gpon.u_k.answer", "257.get=0 ", "one space");
	refuse("gpon.u_k.answer", "257.get=0\t7.get=0", "one space");
	refuse("gpon.u_k.answer", "257.get=0 7.get=X", "\"7.get=X\"");
	/* the item count: at most hi, the count named */
	{
		strbuf sb;
		sb_init(&sb, v, sizeof v);
		for (u32 i = 0; i < 32; i++)
			sb_printf(&sb, "%s%u.get=0", i ? " " : "", 1000 + i);
		accept("gpon.u_k.answer", v);
		check(gk_list_items(v) == 32, "P 32 items counted");
		sb_printf(&sb, " 2000.get=0");
		refuse("gpon.u_k.answer", v, "33 rows, at most 32");
		sb_init(&sb, v, sizeof v);
		for (u32 i = 0; i < 17; i++)
			sb_printf(&sb, "%s%s.%s", i ? " " : "", i % 2 ? "-family" : "+model", omng_prow_switch_word(i / 2u));
		refuse("gpon.u_k.fact", v, "17 rows, at most 16");
	}
	check(gk_list_items("") == 0 && gk_list_items("a") == 1 && gk_list_items("a b c") == 3, "P items counted per word");
	check(gk_list_max(gk_row("gpon.onu.uni_type")) == 0 && gk_list_max(NULL) == 0, "P an option that is no list: 0");
	/* parse(format(r)) == r over the accepted items above (the grammar's own promise, read through the validator's kinds) */
	{
		static const struct { enum omng_prow_kind k; const char *s; } R[] = {
			{ OMNG_PROW_ANSWER, "00257.get=0" }, { OMNG_PROW_ANSWER, "171.create.1=6" }, { OMNG_PROW_ATTR, "84.16=absent" },
			{ OMNG_PROW_CLASS, "350=absent" } };
		for (u32 i = 0; i < ARRAY_LEN(R); i++) {
			struct omng_prow a, b;
			char out[96];
			memset(&a, 0, sizeof a);
			memset(&b, 0, sizeof b);
			bool ok = omng_prow_parse(R[i].k, R[i].s, &a, NULL, 0);
			omng_prow_format(&a, out, sizeof out);
			ok = ok && omng_prow_parse(R[i].k, out, &b, NULL, 0) && prow_eq(&a, &b);
			snprintf(t, sizeof t, "P parse(format(\"%s\")) == parse(\"%s\") (format \"%s\")", R[i].s, R[i].s, out);
			check(ok, t);
		}
	}
}

/*@ W1446 ED1 (4), TASKS #871: THE UNIT'S OWN CARD VALUES (gpon.onu.unit_cell, GKF_UCELL) — the row, its form, every coordinate
 * kind's width at its edge, the at-most-once rule by the coordinate's numbers, the item bound, and a refusal that never quotes
 * the value (it is the unit's own) */
static void unit_cell(void)
{
	const char *k = "gpon.onu.unit_cell";
	const struct gpon_key *f = gk_row(k);
	char sp[512], v[8192], why[320], id[32];
	struct gk_ucell c;
	gk_form_spec(f, sp, sizeof sp);
	check(f && f->kind == GKF_UCELL && f->hi == 48u && gk_list_max(f) == 48u && (f->flags & GK_OLT) &&
	      (f->flags & GK_LUCI) && !(f->flags & (GK_DECL | GK_SECRET)) && !f->report &&   /* (r695: the ONT Profile page writes it) */
	      !strcmp(sp, "ucell:48:5.4=ident:20;5.5=ident:20;6.3=ident:8;6.4=ident:14;6.5=ident:4;6.9=ident:20"),
	      "UC gpon.onu.unit_cell: a GKF_UCELL row of 48 items, written by a page, no declaration, no report class; its form names every kind and width");
	check(gk_ucell_width(5, 4) == 20 && gk_ucell_width(5, 5) == 20 && gk_ucell_width(6, 3) == 8 && gk_ucell_width(6, 4) == 14 &&
	      gk_ucell_width(6, 5) == 4 && gk_ucell_width(6, 9) == 20 && !gk_ucell_width(6, 6) && !gk_ucell_width(256, 3) &&
	      !gk_ucell_width(257, 1) && !gk_ucell_width(7, 1), "UC the coordinate kinds: 5.4 5.5 6.3 6.4 6.5 6.9 alone (never 256.3, 257.1, 7.1)");
	accept(k, "6.257.3=ZQ\\x00\\x01\\x02\\x03\\x04\\x05");
	accept(k, "5.257.4=ZQCARDEQUIPMENT77ABC 5.257.5=ZQ\\x20B 6.257.4=ZQVERSION14CHR 6.257.5=ZQVN 6.384.9=E\\0");
	accept(k, "6.384.5=ZQVN\\0\\0");   /* (a trailing \0 past the field: padding) */
	check(gk_ucell_parse("6.0257.3=\\x41\\0B", &c, why, sizeof why) && c.cls == 6 && c.inst == 257 && c.attr == 3 && c.len == 8 &&
	      c.b[0] == 0x41 && c.b[1] == 0 && c.b[2] == 'B' && c.b[3] == 0 && c.b[7] == 0,
	      "UC an item's bytes: \\xHH, a zero byte in the middle (a serial is bytes), padded with 0x00 to the width");
	refuse(k, "6.257.4=ZQVERSION14CHRS", "holds 14 bytes at most");
	refuse(k, "6.257.5=ZQVNX", "holds 4 bytes at most");
	refuse(k, "6.257.6=1", "no attribute of the card identity");
	refuse(k, "256.0.3=ZQ", "no attribute of the card identity");
	refuse(k, "6.65536.3=ZQ", "CLASS.INSTANCE.ATTR=VALUE");
	refuse(k, "6.0x101.3=ZQ", "CLASS.INSTANCE.ATTR=VALUE");
	refuse(k, "6.257.3=", "VALUE is missing");
	refuse(k, "6.257.3=ZQ\\q", "a backslash");
	refuse(k, "6.257.5=ZQVN 6.0257.5=ZQVM", "6.257.5 is named twice");
	refuse(k, "6.257.5=ZQ'N", "a blank or a quote");
	check(ck(k, "6.257.5=ZQ'N", why, sizeof why) == GK_REFUSED && !strstr(why, "ZQ") &&
	      ck(k, "6.257.5=ZQVN 6.257.5=ZQVM", why, sizeof why) == GK_REFUSED && !strstr(why, "ZQ") &&
	      ck(k, " 6.257.5=ZQVN", why, sizeof why) == GK_REFUSED && !strstr(why, "ZQ"),
	      "UC a refusal names the option and the reason, never the value (the unit's own)");
	check(gk_list_item_id(f, "6.0257.03=ZQVN", id, sizeof id) && !strcmp(id, "6.257.3") && !gk_list_item_id(f, "6.257=ZQ", id, sizeof id),
	      "UC the at-most-once identity is the coordinate's numbers");
	{
		size_t n = 0;
		for (unsigned i = 0; i < 49u; i++)
			n += (size_t)snprintf(v + n, sizeof v - n, "%s5.%u.4=ZQ", i ? " " : "", 256u + i);
		refuse(k, v, "at most 48");
		v[strlen(v) - strlen(" 5.304.4=ZQ")] = 0;
		accept(k, v);
	}
}

/* THE CUSTOM PROFILE's options — the TYPE key gpon.@profile.OPTION answers for gpon.u_NAME.OPTION (by the
 * name alone), each option's form and its rules (every bound at its edge, every list's at-most-once rule), C2 on the six common
 * options, the row grammar's POLICY and SWITCH kinds both ways */ /*@ W1334 §5.6 (step 6) */
static void profile_section(void)
{
	static const struct { const char *opt; enum gk_kind kind; unsigned hi; const char *form; } O[] = {
		{ "label", GKF_TEXT, 64, "text:64" }, { "base", GKF_PERSONA, 0, "enum:auto|generic" },
		{ "cell", GKF_PCELL, 32, "pcell:32:" }, { "class", GKF_PROW, 32, "prow:class:32" }, { "attr", GKF_PROW, 32, "prow:attr:32" },
		{ "answer", GKF_PROW, 32, "prow:answer:32:" }, { "policy", GKF_PPOLICY, 16, "ppolicy:16:" },
		{ "fact", GKF_PROW, 16, "prow:fact:16:" } };
	char t[512], sp[2048], v[4096], why[320], sec[32];
	(void)gk_persona_devices_set(NULL);
	for (u32 i = 0; i < ARRAY_LEN(O); i++) {
		char tk[64], uk[64];
		snprintf(tk, sizeof tk, "gpon.@profile.%s", O[i].opt);
		snprintf(uk, sizeof uk, "gpon.u_my_ont_2.%s", O[i].opt);
		const struct gpon_key *f = gk_row(tk);
		gk_form_spec(f, sp, sizeof sp);
		snprintf(t, sizeof t, "PS %s: a row of kind %s, at most %u, its form \"%s…\" (got \"%.60s\")", tk, gk_kind_name(O[i].kind),
			 O[i].hi, O[i].form, sp);
		check(f && f->kind == O[i].kind && f->hi == O[i].hi && !strncmp(sp, O[i].form, strlen(O[i].form)) &&
		      !(f->flags & (GK_LUCI | GK_DECL | GK_OLT | GK_SECRET)), t);   /* (r695: no page writes a section's option — the
											 * editor saves the profile's document) */
		snprintf(t, sizeof t, "PS %s answers for %s (the section's name alone says what it is)", tk, uk);
		check(f && gk_row(uk) == f, t);
	}
	/* the section's name: u_ + 1 to 22 of a-z 0-9 _ */
	check(gk_row("gpon.u_a.cell") && gk_row("gpon.u_abcdefghijklmnopqrstuv.cell") && !gk_row("gpon.u_abcdefghijklmnopqrstuvw.cell") &&
	      !gk_row("gpon.u_.cell") && !gk_row("gpon.u_My.cell") && !gk_row("gpon.u-x.cell") && !gk_row("gpon.x_y.cell") &&
	      !gk_row("gpon.u_x.nosuch") && !gk_row("gpon.u_x.cell.more") && !gk_row("network.u_x.cell") && !gk_row("gpon.onu.cell"),
	      "PS a profile section's name: u_ + 1 to 22 of a-z 0-9 _ (23 refused), lower case, in gpon; an unknown option unknown");
	check(gk_check("gpon.u_x.nosuch", "1", NULL, NULL, why, sizeof why) == GK_UNKNOWN && strstr(why, "gpon.u_x.nosuch"),
	      "PS an option a profile section does not have: UNKNOWN, named");
	check(gk_profile_option("gpon.u_ab_9.fact", sec, sizeof sec) && !strcmp(gk_profile_option("gpon.u_ab_9.fact", NULL, 0), "fact") &&
	      !strcmp(sec, "u_ab_9") && !gk_profile_option("gpon.@profile.fact", NULL, 0) && !gk_profile_option(NULL, NULL, 0),
	      "PS gk_profile_option: the option and the section of a profile key, nothing else");
	/* label: printable text, up to 64 */
	memset(v, 'a', 64);
	v[64] = 0;
	accept("gpon.u_x.label", v);
	v[64] = 'a';
	v[65] = 0;
	refuse("gpon.u_x.label", v, "64 characters");
	accept("gpon.u_x.label", "FGW6 at home (MEO)");
	refuse("gpon.u_x.label", "tab\there", NULL);
	/* base: auto, generic or a device of the installed library — never another custom profile (the prefix is reserved) */
	accept("gpon.u_x.base", "auto");
	accept("gpon.u_x.base", "generic");
	refuse("gpon.u_x.base", "fgw6", "auto or generic");
	check(gk_persona_devices_set("fgw6|zte_f601"), "PS base: the library's names kept");
	accept("gpon.u_x.base", "fgw6");
	refuse("gpon.u_x.base", "u_other", NULL);
	check(!gk_persona_devices_set("fgw6|u_other") && !gk_persona_devices(), "PS no library device is named u_… (the prefix is reserved)");
	(void)gk_persona_devices_set(NULL);
	/* cell: COORD=VALUE, by the cell's own form, never a common cell, never empty, each COORD once */
	accept("gpon.u_x.cell", "257.3=340");
	accept("gpon.u_x.cell", "257.3=0x154");
	accept("gpon.u_x.cell", "256.4=2");
	accept("gpon.u_x.cell", "7.1.5=CXC\\x20173\\x203067/1\\x20R1A");
	accept("gpon.u_x.cell", "7.0.5=\\0");                 /* zero bytes ARE a product code (a stock ONT's own: C2 is the six's) */
	accept("gpon.u_x.cell", "7.0.6=00112233445566778899AABBCCDDEEFF");
	accept("gpon.u_x.cell", "7.0.2=1 7.0.3=0 7.0.4=1 7.1.2=0 7.1.3=1 7.1.4=0 257.3=1 256.4=0 7.0.5=A 7.1.5=B 7.0.6=00112233445566778899aabbccddeeff "
	       "7.1.6=00112233445566778899aabbccddeeff");
	refuse("gpon.u_x.cell", "256.1=HWTC", "set on the unit itself");
	refuse("gpon.u_x.cell", "257.2=133", "set on the unit itself");
	refuse("gpon.u_x.cell", "7.0.1=V1", "set on the unit itself");
	refuse("gpon.u_x.cell", "999.1=1", "not a cell of the identity");
	refuse("gpon.u_x.cell", "7[0].5=A", "not a cell of the identity");
	refuse("gpon.u_x.cell", "257.3=", "VALUE is missing");
	refuse("gpon.u_x.cell", "257.3", "COORD=VALUE");
	refuse("gpon.u_x.cell", "=1", "COORD=VALUE");
	refuse("gpon.u_x.cell", "257.3=65536", "65535");
	refuse("gpon.u_x.cell", "256.4=3", "one of: 0, 1, 2");
	refuse("gpon.u_x.cell", "7.0.6=abc", "16 bytes");
	refuse("gpon.u_x.cell", "7.0.5=XXXXXXXXXXXXXXXXXXXXXXXXXX", NULL);
	refuse("gpon.u_x.cell", "7.0.5=a b", "the row \"b\"");     /* a blank parts items: inside a text it is \x20 */
	refuse("gpon.u_x.cell", "257.3=1 257.3=2", "257.3 is named twice");
	refuse("gpon.u_x.cell", "257.3=1  256.4=2", "one space");
	/* an item at most GK_PCELL_ITEM_MAX bytes (127: 7.0.5 with each of its 25 bytes written \xHH is 106) */
	{
		/* the edge: "7.0.5=A" + 60 × "\0" is 127 bytes and valid (padding past the field is harmless); "7.0.5=AB" + the same
		 * 60 is 128, valid but for its length */
		char e127[GK_PCELL_ITEM_MAX + 1], e128[GK_PCELL_ITEM_MAX + 2];
		strbuf a, b;
		sb_init(&a, e127, sizeof e127);
		sb_init(&b, e128, sizeof e128);
		sb_puts(&a, "7.0.5=A");
		sb_puts(&b, "7.0.5=AB");
		for (u32 i = 0; i < 60; i++) {
			sb_puts(&a, "\\0");
			sb_puts(&b, "\\0");
		}
		snprintf(t, sizeof t, "PS cell: an item of %u bytes taken (%u, %s)", GK_PCELL_ITEM_MAX, a.len, why);
		check(sb_ok(&a) && a.len == GK_PCELL_ITEM_MAX && gk_check("gpon.u_x.cell", e127, NULL, NULL, why, sizeof why) == GK_OK, t);
		snprintf(t, sizeof t, "PS cell: an item of %u bytes refused as longer than any (%s)", b.len, why);
		check(sb_ok(&b) && b.len == GK_PCELL_ITEM_MAX + 1 && gk_check("gpon.u_x.cell", e128, NULL, NULL, why, sizeof why) == GK_REFUSED &&
		      strstr(why, "longer than any row"), t);
	}
	/* class / attr / answer: the row grammars, unchanged, under the profile's keys */
	accept("gpon.u_x.class", "350=absent 65535=present");
	refuse("gpon.u_x.class", "350=rw", "the row");
	accept("gpon.u_x.attr", "84.16=absent");
	refuse("gpon.u_x.attr", "84.17=r", "the row");
	accept("gpon.u_x.answer", "281.set/0x0080=0 171.create.1=6");
	refuse("gpon.u_x.answer", "257.get=8", "the row");
	{
		strbuf sb;
		sb_init(&sb, v, sizeof v);
		for (u32 i = 0; i < 32; i++)
			sb_printf(&sb, "%s%u=absent", i ? " " : "", 1000 + i);
		accept("gpon.u_x.class", v);
		sb_puts(&sb, " 2000=absent");
		refuse("gpon.u_x.class", v, "33 rows, at most 32");
	}
	/* policy: NAME=WORD of PROFILE_POLICY, or a number in iop_mask's range; each NAME once */
	accept("gpon.u_x.policy", "unknown_class=4");
	accept("gpon.u_x.policy", "unsupported=refuse");
	accept("gpon.u_x.policy", "iop_mask=0x10");
	accept("gpon.u_x.policy", "iop_mask=4294967295");
	accept("gpon.u_x.policy", "iop_mask=0");
	accept("gpon.u_x.policy", "dying_gasp=off");
	accept("gpon.u_x.policy", "card_identity=all");
	accept("gpon.u_x.policy", "ext_vlan_tpid_8100=on table_with_others=all get_undefined=9_masks");
	accept("gpon.u_x.policy", "unknown_class=0 create_unknown_class=unknown_class");   /*@ (W1334 C5) */
	accept("gpon.u_x.policy", "unknown_class=4 create_unknown_class=0");
	accept("gpon.u_x.policy", "create_unknown_class=default");
	refuse("gpon.u_x.policy", "unknown_class=5", "not one of that row's words");
	refuse("gpon.u_x.policy", "create_unknown_class=5", "not one of that row's words");
	refuse("gpon.u_x.policy", "unknown_class=unknown_class", "not one of that row's words");
	refuse("gpon.u_x.policy", "iop_mask=4294967296", "range");
	refuse("gpon.u_x.policy", "iop_mask=0x100000000", "range");
	refuse("gpon.u_x.policy", "iop_mask=-1", "range");
	refuse("gpon.u_x.policy", "iop_mask=on", "range");
	refuse("gpon.u_x.policy", "nosuch=1", "a row of the answer policy");
	refuse("gpon.u_x.policy", "unknown_class=", "WORD is missing");
	refuse("gpon.u_x.policy", "unknown_class", "NAME=WORD");
	refuse("gpon.u_x.policy", "dying_gasp=on dying_gasp=off", "dying_gasp is named twice");
	refuse("gpon.u_x.policy", "unsupported=strict", NULL);     /* r683's word: the grammar of the retired option, not this one */
	{
		strbuf sb;
		sb_init(&sb, v, sizeof v);
		for (u32 i = 0; i < PP__N; i++) {
			char w[32];
			if (PROFILE_POLICY[i].words)
				(void)profile_list_item(PROFILE_POLICY[i].words, 0, w, sizeof w);
			else
				snprintf(w, sizeof w, "16");
			sb_printf(&sb, "%s%s=%s", i ? " " : "", PROFILE_POLICY[i].name, w);
		}
		snprintf(t, sizeof t, "PS policy: every row of the policy once (%u items) is one list", (unsigned)PP__N);
		check(gk_check("gpon.u_x.policy", v, NULL, NULL, why, sizeof why) == GK_OK && PP__N <= 16u, t);
	}
	/* fact: +LAYER.KIND / -LAYER.KIND, LAYER model | family, KIND a fact kind or a cell's row; each pair once */
	accept("gpon.u_x.fact", "+model.policy");
	accept("gpon.u_x.fact", "-family.omcc");
	accept("gpon.u_x.fact", "+model.known_classes -model.sw_hash_0 +family.policy");
	refuse("gpon.u_x.fact", "+device.policy", "LAYER model or family");
	refuse("gpon.u_x.fact", "+stack.policy", "LAYER model or family");
	refuse("gpon.u_x.fact", "+model.quirks", "neither a kind of fact nor a cell");
	refuse("gpon.u_x.fact", "+family.nosuch", "neither a kind of fact nor a cell");
	refuse("gpon.u_x.fact", "model.policy", "LAYER model or family");
	refuse("gpon.u_x.fact", "+model.policy -model.policy", "model.policy is named twice");
	{
		strbuf sb;
		const char *w;
		u32 n = 0;
		sb_init(&sb, v, sizeof v);
		for (u32 i = 0; n < 16 && (w = omng_prow_switch_word(i)); i++, n++)
			sb_printf(&sb, "%s+model.%s", n ? " " : "", w);
		accept("gpon.u_x.fact", v);
		sb_printf(&sb, " -family.%s", omng_prow_switch_word(0));
		refuse("gpon.u_x.fact", v, "17 rows, at most 16");
	}
	/* the switch words are the tables' (PROFILE_FACTS' kinds, then the cell rows), the layers model | family */
	{
		u32 nk = 0, nc = 0, n = 0;
		for (size_t i = 0; i < PROFILE_FIELDS_N; i++)
			nc += PROFILE_FIELDS[i].cell != NULL;
		while (omng_prow_switch_word(n))
			n++;
		for (size_t i = 0; i < PROFILE_FACTS_N; i++)   /*@ (W1334 §5.5, part O3: the kinds a switch names, PROFILE_FACTS' `sw` rows) */
			nk += PROFILE_FACTS[i].sw;
		check(n == nk + nc && nk == 9u && !strcmp(omng_prow_switch_word(0), PROFILE_FACTS[0].kind) &&
		      !strcmp(omng_prow_switch_word(nk), "vendor_id") && !strcmp(omng_prow_layer_words()[1], "family") &&
		      !omng_prow_layer_words()[2], "PS the switches' KINDs: the fact kinds a switch names, then the cell rows; LAYERs "
		      "model, family");
		gk_form_spec(gk_row("gpon.@profile.fact"), sp, sizeof sp);
		check(strstr(sp, ":policy|known_classes|") && strstr(sp, "|omcc|") && !strstr(sp, "quirks") && !strstr(sp, "sink_classes") &&
		      strstr(sp, ":model|family") &&
		      !strcmp(sp + strlen(sp) - 13, ":model|family"), "PS fact's form: prow:fact:16:KINDS:model|family");
		gk_form_spec(gk_row("gpon.@profile.cell"), sp, sizeof sp);
		check(strstr(sp, "257.3=num:0:65535;") && strstr(sp, "256.4=enum:0|1|2;") && strstr(sp, "7.1.6=hex:16") &&
		      !strstr(sp, "256.1=") && !strstr(sp, "257.2=") && !strstr(sp, "7.0.1="), "PS cell's form: every non-common cell with its form");
		gk_form_spec(gk_row("gpon.@profile.policy"), sp, sizeof sp);
		check(strstr(sp, "ppolicy:16:unknown_class=enum:default|4|0;create_unknown_class=enum:unknown_class|default|4|0;") &&
		      strstr(sp, ";iop_mask=num:0:4294967295;") &&
		      strstr(sp, ";dying_gasp=enum:on|off"), "PS policy's form: every row of the policy, its words or its form");
	}
	/* the row grammar both ways for the two new kinds: parse(format(r)) == r, the canonical text */
	{
		static const struct { enum omng_prow_kind k; const char *s, *canon; } R[] = {
			{ OMNG_PROW_POLICY, "iop_mask=0x10", "iop_mask=16" }, { OMNG_PROW_POLICY, "unknown_class=4", "unknown_class=4" },
			{ OMNG_PROW_POLICY, "iop_mask=010", "iop_mask=10" }, { OMNG_PROW_SWITCH, "-family.omcc", "-family.omcc" },
			{ OMNG_PROW_SWITCH, "+model.policy", "+model.policy" } };
		for (u32 i = 0; i < ARRAY_LEN(R); i++) {
			struct omng_prow a, b;
			char out[96];
			memset(&a, 0, sizeof a);
			memset(&b, 0, sizeof b);
			bool ok = omng_prow_parse(R[i].k, R[i].s, &a, NULL, 0);
			omng_prow_format(&a, out, sizeof out);
			ok = ok && !strcmp(out, R[i].canon) && omng_prow_parse(R[i].k, out, &b, NULL, 0) && prow_eq(&a, &b) &&
			     a.pick == b.pick && a.num == b.num;
			snprintf(t, sizeof t, "PS parse(format(\"%s\")) == parse(\"%s\"), canonical \"%s\" (got \"%s\")", R[i].s, R[i].s,
				 R[i].canon, out);
			check(ok, t);
		}
	}
	/* the list's identity of an item (what it names at most once) */
	{
		char id[24];
		check(gk_list_item_id(gk_row("gpon.@profile.cell"), "257.3=1", id, sizeof id) && !strcmp(id, "257.3") &&
		      gk_list_item_id(gk_row("gpon.@profile.policy"), "iop_mask=0x10", id, sizeof id) && !strcmp(id, "iop_mask") &&
		      gk_list_item_id(gk_row("gpon.@profile.fact"), "-family.omcc", id, sizeof id) && !strcmp(id, "family.omcc") &&
		      !gk_list_item_id(gk_row("gpon.@profile.class"), "350=absent", id, sizeof id) &&
		      !gk_list_item_id(gk_row("gpon.@profile.fact"), "+device.omcc", id, sizeof id),
		      "PS gk_list_item_id: a cell's COORD, a policy item's NAME, a switch's LAYER.KIND; none for the other lists");
	}
	/* C2: the six common options — no value is "not set": zero bytes only refused (the option removed is the switch) */
	refuse("gpon.onu.vendor_id", "\\0", "zero bytes only");
	refuse("gpon.onu.equipment_id", "\\0\\0\\0", "zero bytes only");
	refuse("gpon.onu.ont_version", "\\x00", "zero bytes only");
	refuse("gpon.onu.omcid_version", "\\0", "zero bytes only");
	refuse("gpon.onu.omcid_version2", "\\x00\\0", "zero bytes only");
	accept("gpon.onu.omcid_version", "V1\\0");
	accept("gpon.onu.vendor_id", "");                            /* the option removed: the switch off */
	refuse("gpon.onu.omcc_version", "0", "OMCC");
	check(gk_form_check("cell:7.0.5", "ident:25", "\\0", why, sizeof why) == GK_OK &&
	      gk_form_check("cell:256.1", "ident:4:1", "\\0", why, sizeof why) == GK_REFUSED && strstr(why, "zero bytes only") &&
	      gk_form_check("cell:256.1", "ident:4:1", "HWTC", why, sizeof why) == GK_OK &&
	      gk_form_check("cell:256.1", "ident:4:2", "HWTC", why, sizeof why) == GK_UNKNOWN,
	      "PS C2 by form: ident:N:1 refuses zero bytes only, ident:N takes them, another flag is no form");
}

/*@ W1334 §5.6 THE COMPARISON behind persona.overrides[] (gpon_keys.h gk_compare / gk_form_same): its shared vectors, the
 * "compare" member of src/common/key_vectors.json — every outcome the contract names, and the forms that compare by meaning */
static void compare_vectors(const char *path)
{
	static char text[256 * 1024];
	FILE *fp = fopen(path, "r");
	size_t n = fp ? fread(text, 1, sizeof text - 1, fp) : 0;
	struct jv doc, arr, c;
	struct jit it;
	u32 cases = 0, seen[3] = { 0 };
	char t[512];
	if (fp)
		fclose(fp);
	text[n] = 0;
	bool read = n > 0 && n < sizeof text - 1 && jv_strict(text, (u32)n, 8, true, &doc) && jv_get(doc, "compare", &arr) &&
		    jv_is(arr, '[');
	check(read, "C the comparison's vectors: key_vectors.json read, its member compare an array");
	if (!read)
		return;
	jit_start(arr, &it);
	while (jit_next(&it, NULL, &c)) {
		static const char *const W[] = { "none", "same", "differs" };
		char form[96] = "", want[16] = "", ov[160], oh[80], mv[160], mh[80];
		struct jv o, m;
		struct gk_cmp_side os = { NULL, NULL }, ms = { NULL, NULL };
		bool hav_o = jv_get(c, "owner", &o) && !jv_is_null(o), hav_m = jv_get(c, "model", &m) && !jv_is_null(m);
		(void)jv_get_str(c, "form", form, sizeof form);
		(void)jv_get_str(c, "want", want, sizeof want);
		if (hav_o) {
			os.value = jv_get_str(o, "value", ov, sizeof ov) ? ov : NULL;
			os.hex = jv_get_str(o, "hex", oh, sizeof oh) ? oh : NULL;
		}
		if (hav_m) {
			ms.value = jv_get_str(m, "value", mv, sizeof mv) ? mv : NULL;
			ms.hex = jv_get_str(m, "hex", mh, sizeof mh) ? mh : NULL;
		}
		int r = gk_compare(form, hav_o ? &os : NULL, hav_m ? &ms : NULL);
		cases++;
		if (r >= 0 && r < 3)
			seen[r]++;
		snprintf(t, sizeof t, "C case %u (%s): owner %s / %s, model %s / %s -> %s, want %s", cases, form, os.value ? os.value : "-",
			 os.hex ? os.hex : "-", ms.value ? ms.value : "-", ms.hex ? ms.hex : "-", (r >= 0 && r < 3) ? W[r] : "?", want);
		check(r >= 0 && r < 3 && !strcmp(W[r], want), t);
	}
	snprintf(t, sizeof t, "C the vectors hold every outcome (%u none, %u same, %u differs; %u cases)", seen[0], seen[1], seen[2], cases);
	check(cases >= 20 && seen[0] && seen[1] && seen[2], t);
}

/* the profile draft's section keys (omng_draft.h) — gpon.u_NAME.OPTION beside gpon.onu.OPTION, ONE section, and the
 * section gpon.onu.persona names (the draft's, else the saved one's) */ /*@ W1334 §5.6 */
static void draft(void)
{
	static struct omng_draft d;
	static char buf[8192];
	const char *w[64];
	char why[320], t[512];
	static const struct { const char *json, *want; } BAD[] = {
		{ "{\"gpon.u_a.cell\":\"257.3=1\",\"gpon.u_b.label\":\"x\"}", "gpon.u_b.label: a draft sets one custom profile, and it names u_a" },
		{ "{\"gpon.u_a.nosuch\":\"1\"}", "gpon.u_a.nosuch is not an option of the identity" },
		{ "{\"gpon.u_A.cell\":\"257.3=1\"}", "gpon.u_A.cell is not an option of the identity" },
		{ "{\"gpon.u_a.label\":[\"x\"]}", "gpon.u_a.label takes one value, not a list" },
		{ "{\"gpon.u_a.cell\":\"257.3=1\",\"gpon.u_a.cell\":\"256.4=2\"}", "gpon.u_a.cell is given twice" },
	};
	check(omng_draft_olt_keys() + omng_draft_profile_keys() <= OMNG_DRAFT_KEYS && omng_draft_profile_keys() == 8u,
	      "DR the draft holds every identity option and one custom profile's eight");
	for (u32 i = 0; i < ARRAY_LEN(BAD); i++) {
		int r = omng_draft_parse(BAD[i].json, (u32)strlen(BAD[i].json), &d, why, sizeof why);
		snprintf(t, sizeof t, "DR draft %u refused (%s), the reason \"%s\"", i, why, BAD[i].want);
		check(r == -1 && strstr(why, BAD[i].want) && d.n == 0 && !d.section[0], t);
	}
	const char *ok = "{\"gpon.onu.persona\":\"u_my_ont\",\"gpon.u_my_ont.label\":\"Mine\",\"gpon.u_my_ont.cell\":[\"257.3=340\","
			 "\"256.4=2\"],\"gpon.u_my_ont.policy\":\"\",\"gpon.onu.vendor_id\":\"HWTC\"}";
	check(omng_draft_parse(ok, (u32)strlen(ok), &d, why, sizeof why) == 0 && d.n == 5 && !strcmp(d.section, "u_my_ont") &&
	      omng_draft_find(&d, "gpon.u_my_ont.cell") && omng_draft_find(&d, "gpon.u_my_ont.cell")->list &&
	      !strcmp(omng_draft_find(&d, "gpon.u_my_ont.cell")->val, "257.3=340 256.4=2") &&
	      !omng_draft_find(&d, "gpon.u_my_ont.label")->list && !omng_draft_find(&d, "gpon.u_my_ont.policy")->val[0],
	      "DR a draft with one section's keys: kept with the section, a list joined by one blank, \"\" = unset");
	check(omng_draft_section(&d, "auto", why, sizeof why) == 0, "DR the draft's own gpon.onu.persona names the section: taken");
	{
		int nw = omng_draft_words(&d, buf, sizeof buf, w, ARRAY_LEN(w));
		bool ok2 = nw == 7 && !strcmp(w[1], "uci:gpon.u_my_ont.label=Mine") && !strcmp(w[2], "uci:gpon.u_my_ont.cell=") &&
			   !strcmp(w[3], "uci:gpon.u_my_ont.cell+=257.3=340") && !strcmp(w[5], "uci:gpon.u_my_ont.policy=");
		snprintf(t, sizeof t, "DR the journal's words name the section's own keys (%d words)", nw);
		check(ok2, t);
	}
	const char *other = "{\"gpon.u_b.cell\":\"257.3=1\"}";
	check(omng_draft_parse(other, (u32)strlen(other), &d, why, sizeof why) == 0 &&
	      omng_draft_section(&d, "u_b", why, sizeof why) == 0 &&
	      omng_draft_section(&d, "u_a", why, sizeof why) == -1 && strstr(why, "gpon.u_b.cell") && strstr(why, "(u_a)") &&
	      omng_draft_section(&d, NULL, why, sizeof why) == -1 && strstr(why, "(none)") &&
	      omng_draft_section(&d, "auto", why, sizeof why) == -1,
	      "DR a section the saved gpon.onu.persona does not name: refused, both named; none saved: refused");
	const char *mv = "{\"gpon.onu.persona\":\"u_a\",\"gpon.u_b.cell\":\"257.3=1\"}";
	check(omng_draft_parse(mv, (u32)strlen(mv), &d, why, sizeof why) == 0 && omng_draft_section(&d, "u_b", why, sizeof why) == -1 &&
	      strstr(why, "(u_a)"), "DR the draft's own gpon.onu.persona decides over the saved one");
	const char *plain = "{\"gpon.onu.vendor_id\":\"HWTC\"}";
	check(omng_draft_parse(plain, (u32)strlen(plain), &d, why, sizeof why) == 0 && !d.section[0] &&
	      omng_draft_section(&d, "u_a", why, sizeof why) == 0, "DR a draft with no section key: no section to judge");
}

/*@ PI (part O5b): the item walk's own cases — every item reported, the walk going on past a refusal; an item its grammar refuses
 * names no COORD; the later of two naming one NAME refused; the count and a fault of the whole value with no item; no list, no
 * report. NL (W1419 S4): which lines need the library's names — by the row's KIND, never by the key's name */
static void items(void)
{
	static const struct { const char *key, *value; int r; const char *want; } C[] = {
		{ "gpon.u_x.policy", "dying_gasp=on bogus=1 dying_gasp=off", GK_REFUSED, "dying_gasp=on|ok/bogus=1|no/dying_gasp=off|no" },
		{ "gpon.u_x.cell", "257.3= 257.3=340", GK_REFUSED, "257.3=|no/257.3=340|ok" },
		{ "gpon.u_x.cell", "257.3=340 256.4=2", GK_OK, "257.3=340|ok/256.4=2|ok" },
		{ "gpon.u_x.answer", " 84.set=0", GK_REFUSED, "-|no" },
	};
	struct itc x;
	char t[600], got[600];
	for (u32 i = 0; i < ARRAY_LEN(C); i++) {
		int r;
		memset(&x, 0, sizeof x);
		r = gk_check_items(C[i].key, C[i].value, itc_cb, &x);
		got[0] = 0;
		for (u32 k = 0; k < x.n && k < ARRAY_LEN(x.rep); k++)
			snprintf(got + strlen(got), sizeof got - strlen(got), "%s%s", k ? "/" : "", x.rep[k]);
		snprintf(t, sizeof t, "PI %s = \"%s\": reported %s (want %s)", C[i].key, C[i].value, got, C[i].want);
		check(r == C[i].r && !strcmp(got, C[i].want), t);
	}
	{
		static char v[33 * 12];
		v[0] = 0;
		for (u32 i = 0; i < 33; i++)
			snprintf(v + strlen(v), sizeof v - strlen(v), "%s%u.get=0", i ? " " : "", 1000u + i);
		memset(&x, 0, sizeof x);
		check(gk_check_items("gpon.u_x.answer", v, itc_cb, &x) == GK_REFUSED && x.items == 33 && x.n == 34 && x.bad == 1 &&
		      strstr(x.first, "33 rows, at most 32"), "PI a list over its most: every item reported, the count with no item");
	}
	memset(&x, 0, sizeof x);
	check(gk_check_items("gpon.onu.vendor_id", "HWTC", itc_cb, &x) == GK_UNKNOWN && x.n == 0 &&
	      gk_check_items("gpon.u_x.policy", "", itc_cb, &x) == GK_OK && x.n == 0,
	      "PI no list option: GK_UNKNOWN, nothing reported; an empty list: taken, nothing reported");
	check(gk_needs_library("gpon.onu.persona", "fgw6") && gk_needs_library("gpon.u_x.base", "fgw6") &&
	      gk_needs_library("gpon.@profile.base", "fgw6") && gk_needs_library("gpon.u_x.base", "u_y"),
	      "NL the library is needed for every line of the persona kind: gpon.onu.persona and a custom profile's base");
	check(!gk_needs_library("gpon.u_x.base", "auto") && !gk_needs_library("gpon.u_x.base", "generic") &&
	      !gk_needs_library("gpon.u_x.base", "") && !gk_needs_library("gpon.onu.persona", NULL) &&
	      !gk_needs_library("gpon.onu.vendor_id", "fgw6") && !gk_needs_library("gpon.u_x.label", "fgw6") &&
	      !gk_needs_library("gpon.u_x.cell", "fgw6") && !gk_needs_library(NULL, "fgw6"),
	      "NL not for auto, generic, an empty value, or a line of another kind (whatever its value)");
}

static void vectors(void)
{
	/*@ W1020 O3: 7.5.1's gtc_cfg_set takes a repeat count 1..3 only */
	refuse("gpon.ploam.rogue_msg_repeat_upstream_reset", "4", "from 1 to 3");
	refuse("gpon.ploam.rogue_msg_repeat_device_reset", "0", "from 1 to 3");
	accept("gpon.ploam.rogue_msg_repeat_upstream_reset", "3");
	accept("gpon.ploam.rogue_msg_repeat_device_reset", "1");
	refuse("gpon.ploam.rogue_msg_id_upstream_reset", "256", "from 0 to 255");
	accept("gpon.ploam.rogue_msg_id_device_reset", "255");
	refuse("gpon.ploam.ploam_timeout_1", "x1", "number");
	refuse("gpon.ploam.ploam_timeout_1", "-5", "number");
	refuse("gpon.ploam.ploam_timeout_1", "4294967296", "number");
	refuse("gpon.ploam.ploam_timeout_1", "10 0", "number");
	accept("gpon.ploam.ploam_timeout_1", "4294967295");
	refuse("gpon.ploam.rogue_msg_enable", "2", "one of: 0, 1");
	accept("gpon.gpe.num_pe", "6");
	refuse("gpon.gpe.num_pe", "7", "from 1 to 6");
	/*@ W1022 50 / 51: the local intent — omcid's own parser */
	refuse("gpon.onu.uvlan", "banana", "VLAN");
	refuse("gpon.onu.uvlan", "99999", "VLAN");
	accept("gpon.onu.uvlan", "100");
	accept("gpon.onu.uvlan", "u");
	accept("gpon.onu.uvlan", "0");
	accept("gpon.onu.tvlan", "2:41,3:43,4:u,5:44@5");
	refuse("gpon.onu.tvlan", "2-41", "pair");
	/*@ W1451 QQ3: the owner's outer tag "S.V:V" — one spelling, the same VLAN both sides, outer 1-4094, no priority, one form per VLAN */
	accept("gpon.onu.tvlan", "200.41:41");
	accept("gpon.onu.tvlan", "2:41,200.43:43,x:46");
	accept("gpon.onu.tvlan", " 4094 . 0 : 0 ");
	refuse("gpon.onu.tvlan", "200.41:42", "not outer.VLAN:VLAN");
	refuse("gpon.onu.tvlan", "0.41:41", "outer 1-4094");
	refuse("gpon.onu.tvlan", "4095.41:41", "outer 1-4094");
	refuse("gpon.onu.tvlan", "200.41@3:41", "no priority");
	refuse("gpon.onu.tvlan", "200.41:41@3", "no priority");
	refuse("gpon.onu.tvlan", "200.41:u", "not outer.VLAN:VLAN");
	refuse("gpon.onu.tvlan", "200.300.41:41", "not outer.VLAN:VLAN");
	refuse("gpon.onu.tvlan", "41:41,200.41:41", "VLAN also delivered by another pair");
	refuse("gpon.onu.tvlan", "200.41:41,300.41:41", "VLAN already named by an earlier pair");
	refuse("gpon.onu.tvlan", "200.41:41,x:41", "VLAN also delivered by another pair");
	/* the router's VLAN carried inside the operator's, "R:S.R": R and S 1-4094 and different, the same R both sides, no
	 * priority, one form per VLAN on both sides */ /*@ W1451 R5 (TASKS #822 option 1) */
	accept("gpon.onu.tvlan", "100:1001.100");
	accept("gpon.onu.tvlan", "2:41,100:1001.100,x:46,200.43:43");
	accept("gpon.onu.tvlan", " 4094 : 1 . 4094 ");
	accept("gpon.onu.tvlan", "100:1001.100,101:1002.101");
	refuse("gpon.onu.tvlan", "100:1001.101", "not VLAN:outer.VLAN");
	refuse("gpon.onu.tvlan", "0:1001.0", "both 1-4094");
	refuse("gpon.onu.tvlan", "100:0.100", "both 1-4094");
	refuse("gpon.onu.tvlan", "100:4095.100", "both 1-4094");
	refuse("gpon.onu.tvlan", "100:100.100", "and different");
	refuse("gpon.onu.tvlan", "100@3:1001.100", "not VLAN:outer.VLAN");
	refuse("gpon.onu.tvlan", "100:1001.100@3", "not VLAN:outer.VLAN");
	refuse("gpon.onu.tvlan", "100:u.100", "not VLAN:outer.VLAN");
	refuse("gpon.onu.tvlan", "100:1001.5.100", "not VLAN:outer.VLAN");
	refuse("gpon.onu.tvlan", "1001:1001,100:1001.100", "VLAN also delivered by another pair");
	refuse("gpon.onu.tvlan", "7:1001,100:1001.100", "VLAN also delivered by another pair");
	refuse("gpon.onu.tvlan", "100:1001.100,200.1001:1001", "VLAN also delivered by another pair");
	refuse("gpon.onu.tvlan", "100:1001.100,101:1001.101", "VLAN already named by an earlier pair");
	refuse("gpon.onu.tvlan", "100:1001.100,100:1002.100", "router VLAN also used by another pair");
	refuse("gpon.onu.tvlan", "100:41,100:1001.100", "router VLAN also used by another pair");
	refuse("gpon.onu.tvlan", "100:1001.100,x:1001", "VLAN also delivered by another pair");
	refuse("gpon.onu.tvlan", "1:2,1:3,1:4,1:5,1:6,1:7,1:8,1:9,1:10,1:11,1:12,1:13,1:14,1:15,1:16,1:17,1:18", "16 pairs");
	refuse("gpon.onu.mgmt_vlan", "0", "1-4094");
	accept("gpon.onu.mgmt_vlan", "4094");
	accept("gpon.onu.uni_type", "veip");
	/* ONE grammar, the reader's — omcid.sh read the port type and the VEIP layout lower-cased */ /*@ W1334 part O5c (W1422 L5) */
	accept("gpon.onu.uni_type", "VEIP");
	accept("gpon.onu.uni_type", "Pptp");
	refuse("gpon.onu.uni_type", "VEIPS", "pptp, veip (in any case)");
	accept("gpon.onu.veip_layout", "PRX126");
	refuse("gpon.onu.veip_layout", "prx", "stock, prx126 (in any case)");
	refuse("gpon.ploam.rogue_msg_enable", "On", NULL);   /* (an enum without lo is its spelling) */
	/* power saving (ME 336): two words, in their own spelling; absent and never are the default, which is never */
	accept("gpon.onu.power_saving", "never");
	accept("gpon.onu.power_saving", "olt");
	accept("gpon.onu.power_saving", "");
	refuse("gpon.onu.power_saving", "OLT", "never, olt");
	refuse("gpon.onu.power_saving", "always", "never, olt");
	refuse("gpon.onu.power_saving", "1", "never, olt");
	refuse("gpon.onu.power_saving", " olt", NULL);
	{
		char dv[16], fs[32] = "";
		const struct gpon_key *k = gk_row("gpon.onu.power_saving");
		bool ok = k && gk_def_value(k, dv, sizeof dv) && str_eq(dv, "never") && gk_def_has(k, "") && gk_def_has(k, "never") &&
			  !gk_def_has(k, "olt");
		if (k)
			gk_form_spec(k, fs, sizeof fs);
		check(ok && str_eq(fs, "enum:never|olt") && str_eq(k->effect, "live") && str_eq(k->owner, "omcid"),
		      "V power_saving: the default is never (absent or never), olt is not; the form enum:never|olt; live, omcid's");
	}
	{
		char w[16], fs[64];
		check(gk_enum_word("gpon.onu.uni_type", "VEIP", w, sizeof w) && str_eq(w, "veip") &&
		      gk_enum_word("gpon.onu.veip_layout", "PrX126", w, sizeof w) && str_eq(w, "prx126") &&
		      !gk_enum_word("gpon.onu.uni_type", "VEIPS", w, sizeof w) && !w[0] && !gk_enum_word("gpon.onu.uni_type", "", w, sizeof w) &&
		      !gk_enum_word("gpon.onu.pon_slot", "4", w, sizeof w) && !gk_enum_word("gpon.onu.uni_type", "veip", w, 4),
		      "V gk_enum_word: the row's own word, the text in any case; none for a refused text, an empty one, a row that is "
		      "no enum, a word that does not fit");
		gk_form_spec(gk_row("gpon.onu.veip_layout"), fs, sizeof fs);
		check(str_eq(fs, "enumi:stock|prx126") && gk_form_same("enumi:pptp|veip", "VEIP", "veip") &&
		      !gk_form_same("enumi:pptp|veip", "VEIP", "pptp") && !gk_form_same("enum:pptp|veip", "VEIP", "veip"),
		      "V the port type's and the VEIP layout's form for a program: enumi (any case), compared as the word");
		check(gk_form_same("enumi", "x", "x") && !gk_form_same("enumi", "x", "X"),
		      "V an enumi form without its words compares by spelling (no word to read)");
		gk_refused_words("gpon.onu.omcc_version", fs, sizeof fs);
		check(!strncmp(fs, "it is not an OMCC version", 25), "V gk_refused_words: the validator's words, never the text");
	}
	accept("gpon.onu.omcc_version", "160");
	refuse("gpon.onu.omcc_version", "135", "OMCC");
	/* the refusal of an unknown code says what the stock firmware sent for it */ /*@ TASKS #707 (W1109) */
	refuse("gpon.onu.omcc_version", "138", "the original firmware sent 130 (0x82) for any other code");
	accept("gpon.onu.nSerial", "HWTC1234ABCD");
	accept("gpon.onu.nSerial", "485754431234ABCD");
	refuse("gpon.onu.nSerial", "HWTC1234", NULL);
	accept("gpon.onu.vendor_id", "HWTC");
	accept("gpon.onu.equipment_id", "MA5671A-G1\\0\\0");
	refuse("gpon.onu.vendor_id", "HWTCX", "field");
	refuse("gpon.onu.ont_version", " lead", NULL);
	refuse("gpon.onu.ont_version", "a\\q", "backslash");
	accept("gpon.onu.omci_loid", "user@isp.example");
	refuse("gpon.onu.omci_loid", "has space", NULL);
	accept("network.lct.ipaddr", "192.168.1.10/24");
	refuse("network.lct.netmask", "255.255.255.0/8", "IPv4");
	refuse("network.lct.gateway", "192.168.01.1", "IPv4");
	accept("network.lct0_dev.macaddr", "1a:2b:3c:4d:5f:0d");
	refuse("network.lct0_dev.macaddr", "1a:2b:3c:4d:5f", "MAC");
	accept("network.host_dev.macaddr", "1a:2b:3c:4d:5f:0b");
	refuse("network.host_dev.macaddr", "00-11-22-33-44-55", "MAC");
	/* N5: a netdev's unicast MAC (omng_mac_check): the refusal says why and what is expected */
	refuse("network.host_dev.macaddr", "00:00:00:00:00:00", "all zeros, not a unicast MAC address");
	refuse("network.host_dev.macaddr", "01:00:5E:00:00:01", "a multicast address, not a unicast MAC address");
	refuse("network.lct0_dev.macaddr", "ff:ff:ff:ff:ff:ff", "the broadcast address, not a unicast MAC address");
	refuse("network.host.macaddr", "03:00:00:00:00:00", "a multicast address");
	accept("network.lct.macaddr", "02:00:00:00:00:01");
	accept("sfp_eeprom.default.a0_vendor_oui", "00:E0:4C");
	refuse("sfp_eeprom.default.a0_vendor_oui", "00E04C", NULL);
	refuse("sfp_eeprom.default.a0_vendor_rev", "ABCDE", NULL);
	accept("sfp_eeprom.default.a0_br_nominal", "factory");
	refuse("sfp_eeprom.default.a0_br_nominal", "256", NULL);
	accept("gpon.onu.mib_file", "data_1g_8q_us1280_ds512.ini");
	refuse("gpon.onu.mib_file", "../etc/passwd", "file name");
	/* the template step's form — a file of /etc/mibs by its name, a blank inside it too, its field's
	 * GK_MIB_FILE_MAX bytes; never a path */ /*@ W1334 part O5c (W1422 L12) */
	accept("gpon.onu.mib_file", "my template.ini");
	refuse("gpon.onu.mib_file", "my template.ini ", NULL);
	refuse("gpon.onu.mib_file", "..", "file name");
	refuse("gpon.onu.mib_file", "a/b.ini", "without /");
	check(gk_row("gpon.onu.mib_file")->hi == GK_MIB_FILE_MAX, "V gpon.onu.mib_file's most bytes = GK_MIB_FILE_MAX (omcid's field)");
	{
		char n[GK_MIB_FILE_MAX + 2];
		memset(n, 'm', GK_MIB_FILE_MAX);
		n[GK_MIB_FILE_MAX] = 0;
		accept("gpon.onu.mib_file", n);
		n[GK_MIB_FILE_MAX] = 'm';
		n[GK_MIB_FILE_MAX + 1] = 0;
		refuse("gpon.onu.mib_file", n, "up to 71 characters");
	}
	/* the log level is THE validator's number (omcid's reader too: "04" is 4) */ /*@ W1334 part O5c */
	accept("gpon.onu.omci_log_level", "04");
	refuse("gpon.onu.omci_log_level", "5", NULL);
	accept("gpon.onu.omci_record", "disabled");
	refuse("gpon.onu.disable_rx_los_status", "0", NULL);
	refuse("nmea.message.time_offset", "1 2", "one word");
	refuse("gpon.onu.fifo_overflow_action", "panic", "restart, reboot, log");
	/* GKF_NUM — ONE grammar with omcid's reader (gk_num): decimal (a leading 0 is decimal) or hex after 0x */ /*@ W1036 (R2 #2) */
	/*@ (W1334 §5.6, part O3: the IOP mask is the custom profile's item iop_mask — omng_num_parse, the same grammar) */
	accept("gpon.u_k.policy", "iop_mask=0x10");
	accept("gpon.u_k.policy", "iop_mask=010");
	accept("gpon.u_k.policy", "iop_mask=08");
	accept("gpon.u_k.policy", "iop_mask=0xFFFFFFFF");
	refuse("gpon.u_k.policy", "iop_mask=0x100000000", "hex after 0x");
	refuse("gpon.u_k.policy", "iop_mask=0x", "hex after 0x");
	refuse("gpon.u_k.policy", "iop_mask=-1", "hex after 0x");
	accept("gpon.onu.pon_slot", "0x0e");
	refuse("gpon.onu.pon_slot", "0x100", "from 0 to 255");
	/* gpon.onu.persona — auto and generic always; a device name only from the list the program set (the INSTALLED
	 * library: omcid's loaded one, config_onu's from `omcid --library-names`); no list = no device name */ /*@ W1153 */
	{
		char sp[256], fm[320];
		check(gk_persona_devices_set(NULL) && gk_persona_devices() == NULL, "V persona: no library known");
		accept("gpon.onu.persona", "auto");
		accept("gpon.onu.persona", "generic");
		refuse("gpon.onu.persona", "fgw6", "auto or generic");
		gk_form_spec(gk_row("gpon.onu.persona"), sp, sizeof sp);
		check(!strcmp(sp, "enum:auto|generic"), "V persona: no library -> the form enum:auto|generic");
		check(gk_persona_devices_set("fgw6|ma5671a_own|g010g_r|zte_f601"), "V persona: the library's names kept");
		accept("gpon.onu.persona", "fgw6");
		accept("gpon.onu.persona", "ma5671a_own");
		accept("gpon.onu.persona", "zte_f601");
		accept("gpon.onu.persona", "generic");
		refuse("gpon.onu.persona", "huawei", "a device of the persona library: fgw6, ma5671a_own, g010g_r, zte_f601");
		refuse("gpon.onu.persona", "FGW6", NULL);
		refuse("gpon.onu.persona", "fgw", NULL);
		refuse("gpon.onu.persona", "fgw6x", NULL);
		refuse("gpon.onu.persona", "Auto", NULL);
		refuse("gpon.onu.persona", "auto ", NULL);
		refuse("gpon.onu.persona", "fgw6|zte_f601", NULL);
		gk_form_spec(gk_row("gpon.onu.persona"), sp, sizeof sp);
		check(!strcmp(sp, "enum:auto|generic|fgw6|ma5671a_own|g010g_r|zte_f601"),
		      "V persona: the form names the library's devices (LuCI's enum validator)");
		gk_format_text(gk_row("gpon.onu.persona"), fm, sizeof fm);
		check(strstr(fm, "fgw6, ma5671a_own, g010g_r, zte_f601") != NULL, "V persona: the format in words names them");
		check(!gk_persona_devices_set("fgw6|") && !gk_persona_devices_set("Fgw6") && !gk_persona_devices_set("fgw6|auto") &&
		      !gk_persona_devices_set("generic") && !gk_persona_devices_set("a b") && !gk_persona_devices_set("|fgw6") &&
		      gk_persona_devices() == NULL, "V persona: a list with a name that is no device name is refused, nothing kept");
		accept("gpon.onu.persona", "auto");
		refuse("gpon.onu.persona", "fgw6", NULL);
		check(gk_persona_devices_set(""), "V persona: an empty library (no device) is a list");
		refuse("gpon.onu.persona", "fgw6", NULL);
		(void)gk_persona_devices_set(NULL);
	}
	library();
	rows();
	{
		/*@ W1189 §2 G4: gpon.onu.mod_omcid is retired — no row, no form (a writer is told the registry does not know it) */
		char why[320];
		check(gk_row("gpon.onu.mod_omcid") == NULL &&
		      gk_check("gpon.onu.mod_omcid", "1", NULL, NULL, why, sizeof why) == GK_UNKNOWN,
		      "V mod_omcid: retired, unknown to the registry");
		/*@ (W1334 §5.6, part O3: the answer rule and the Dying Gasp rule are items of the custom profile's `list policy`) */
		accept("gpon.u_k.policy", "unsupported=refuse");
		accept("gpon.u_k.policy", "unsupported=success");
		accept("gpon.u_k.policy", "unsupported=default");
		refuse("gpon.u_k.policy", "unsupported=strict", "not one of that row's words");
		accept("gpon.u_k.policy", "dying_gasp=off");
		refuse("gpon.u_k.policy", "dying_gasp=0", "not one of that row's words");
	}
	{
		unsigned v = 99;
		check(gk_num("010", &v) && v == 10, "V gk_num: 010 = 10 (never octal)");
		check(gk_num("0x1F", &v) && v == 31 && gk_num("0X1f", &v) && v == 31, "V gk_num: 0x1F = 31");
		check(gk_num("4294967295", &v) && v == 4294967295u && !gk_num("4294967296", NULL), "V gk_num: 2^32 - 1, not 2^32");
		check(!gk_num("", NULL) && !gk_num("0x", NULL) && !gk_num("+1", NULL) && !gk_num(" 1", NULL) && !gk_num("1 ", NULL) &&
		      !gk_num("0x1g", NULL) && !gk_num("1a", NULL) && !gk_num(NULL, NULL), "V gk_num: no sign, no blank, digits only");
	}
}

static void secret(void)
{
	char why[320];
	g_fmt = "hex";
	check(ck("gpon.onu.ploam_password", "c1c2c3c4c5c6c7c8c9ca", why, sizeof why) == GK_OK, "S hex password (fmt hex) accepted");
	check(ck("gpon.onu.ploam_password", "QXCANARYQXCANARY", why, sizeof why) == GK_REFUSED && !strstr(why, "QXCANARY"),
	      "S a refused password's reason carries no part of it");
	g_fmt = NULL;
	check(ck("gpon.onu.ploam_password", "0123456789", why, sizeof why) == GK_OK, "S text password (no fmt) accepted");
	check(ck("gpon.onu.ploam_password", "QXCANARY7701", why, sizeof why) == GK_REFUSED && !strstr(why, "QXCANARY"),
	      "S an 11-character text password refused, the value not in the reason");
}

/* the shipped configuration: "config <type> ['<name>']" / "option <k> '<v>'" (a #-comment after the value allowed) */
static void shipped(const char *dir)
{
	static const char *const files[] = { "gpon", "nmea", "synce", "sfp_eeprom", "sfp_pins", "synce_pins" };
	char path[512], line[1024], sec[128], name[128], t[700], seen[4096] = "";
	for (u32 fi = 0; fi < ARRAY_LEN(files); fi++) {
		snprintf(path, sizeof path, "%s/%s", dir, files[fi]);
		FILE *fp = fopen(path, "r");
		if (!fp) {
			printf("keys_test: no %s\n", path);
			exit(2);
		}
		sec[0] = name[0] = 0;
		while (fgets(line, sizeof line, fp)) {
			char a[128], b[512];
			if (sscanf(line, " config '%127[^']' '%127[^']'", a, sec) == 2 || sscanf(line, " config %127s '%127[^']'", a, sec) == 2) {
				name[0] = 0;
				continue;
			}
			if (sscanf(line, " config %127s", a) == 1 && !strncmp(line + strspn(line, " \t"), "config", 6)) {
				sec[0] = name[0] = 0;
				continue;
			}
			if (sscanf(line, " option '%127[^']' '%511[^']'", a, b) != 2 && sscanf(line, " option %127s '%511[^']'", a, b) != 2)
				continue;
			if (!strcmp(a, "name")) {
				snprintf(name, sizeof name, "%s", b);
				continue;
			}
			char key[384];
			if (!strcmp(files[fi], "sfp_pins") || !strcmp(files[fi], "synce_pins"))
				snprintf(key, sizeof key, "%s.%s.%s", files[fi], name, a);
			else
				snprintf(key, sizeof key, "%s.%s.%s", files[fi], sec, a);
			const struct gpon_key *f = gk_row(key);
			if (!f)
				continue;
			char why[320];
			int r = gk_check(key, b, NULL, NULL, why, sizeof why);
			snprintf(t, sizeof t, "D shipped %s = \"%s\" passes (%s)", key, b, why);
			check(r == GK_OK, t);
			strncat(seen, key, sizeof seen - strlen(seen) - 2);
			strcat(seen, " ");
			if (f->def) {
				char dv[64];
				size_t l = strcspn(f->def, "|");
				snprintf(dv, sizeof dv, "%.*s", (int)l, f->def);
				snprintf(t, sizeof t, "D %s: the default as shipped \"%s\" (def \"%s\") is the shipped value \"%s\"", key, dv,
					 f->def, b);
				check(!strcmp(dv, b), t);
			}
		}
		fclose(fp);
	}
	/* a def whose first item is a value: the shipped file holds the option (a row of a shipped file only — the other
	 * configurations, omci_agent / pon_watch / network, are other packages'); an empty first item: it ships absent */
	for (u32 k = 0; k < GPON_KEYS_N; k++) {
		const struct gpon_key *f = &GPON_KEYS[k];
		char want[400], cfg[64];
		bool in_files = false;
		if (!f->def)
			continue;
		snprintf(cfg, sizeof cfg, "%.*s", (int)strcspn(f->key, "."), f->key);
		for (u32 fi = 0; fi < ARRAY_LEN(files); fi++)
			in_files = in_files || !strcmp(files[fi], cfg);
		if (!in_files)
			continue;
		snprintf(want, sizeof want, "%s ", f->key);
		bool shipped_absent = f->def[0] == '|';
		snprintf(t, sizeof t, "D %s: def \"%s\" says the option ships %s, the shipped configuration %s", f->key, f->def,
			 shipped_absent ? "absent" : "with a value", strstr(seen, want) ? "holds it" : "does not");
		check((strstr(seen, want) != NULL) != shipped_absent, t);
	}
}

int main(int argc, char **argv)
{
	registry();
	flags();
	vectors();
	profile_section();
	unit_cell();
	compare_vectors(argc > 2 ? argv[2] : "src/common/key_vectors.json");
	draft();
	items();
	secret();
	if (argc > 1)
		shipped(argv[1]);
	printf("keys_test: %u checks, %u failed\n", g_n, g_fail);
	return g_fail ? 1 : 0;
}
