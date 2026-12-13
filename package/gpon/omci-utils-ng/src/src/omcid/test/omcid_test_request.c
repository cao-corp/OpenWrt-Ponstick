/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_request.c — THE OLT'S REQUEST READ BY THE MODEL'S CLASS TABLE (W1334 §5.8 line C; TASKS #804). The module passes
 * as the operator's OEM ONT, and an OEM ONT reads a request by ITS class table, not by omcid's.
 *
 * C1 — THE CREATE'S LAYOUT (omcid_me_datapath.c dp_sbc_layout: the accessor's set_by_create of each attribute — the class table
 * in force where the profile states the class, omcid's class elsewhere). Every check here is named "request layout":
 *   t_request_layout_household  no device, and each family of the library alone (no table document): every class the MIB
 *                               registers with a Create action, and every stand-in the default policy's store parses with,
 *                               keeps omcid's own set-by-create mask bit for bit — the household's path cannot move
 *   t_request_layout_models     under each device built on a shipped table document (src/presets/oem_tables, as many as
 *                               ship): every class's layout is the RULE's reading of the device's compiled document (read
 *                               by JSON, not by the loader: S carried, a word without S not, a class the OEM lacks not, a
 *                               word not read omcid's — W1334 part T21); the hand rows of four documents (W1334_parts/
 *                               C1.md) are that reading's KNOWN ANSWERS; a device without a table document as the household;
 *                               the same rule on the synthetic library and on the not-whole test library (a document whose
 *                               lists are not whole, compiled at build time: a set-by-create attribute it did not read is
 *                               the class's own — W1334 part M20)
 *   t_request_create_47         the G-010G-R and the ISAM's ME 47 Create (attribute 13 = 04, the r678 recording's 47 #0x0101):
 *                               attributes 1-9 as sent, attribute 13 stored 00 (CIG's table words it RW: MecMgr keeps 00) and
 *                               NO learning limit of 4 in the driver (the row says 0x3ff, no limit); with no device the same
 *                               Create stores 04 and limits learning to 4 (the control: the probe sees the request)
 *   t_request_set_aside         the G-010G-R with its class facts set aside by the owner (-device.classes): the table document
 *                               is not in force, the same 47 Create stores 04 (omcid's layout)
 *   t_request_mec_302           the owner's mec of a 302 under the G-010G-R: the request it composes is in the layout the
 *                               class's Create parses, so every set-by-create attribute stores the image's value
 *   t_request_refusal           dp_create's set-by-create refusal names only attributes the Create's content carried, on a
 *                               class whose READ layout the validator refuses (C3): CIG's 65528 carries nothing by create, so
 *                               the 0 the ME then holds in 2 (an enumeration of { 2, 1 }) is never answered 3 + its bit; with
 *                               no device the Create is accepted
 *   t_request_create_unread     (C3) a set-by-create the front end did not READ is null and takes omcid's: MitraStar's 299 /
 *                               300 (no meInfo record) under its device — a Create with valid values in omcid's layout is
 *                               answered 0 and stores every set-by-create attribute as sent, as with no device
 *   t_request_create_agree      where the two layouts agree (268, 266, 45, a 47 whose attribute 13 is 0) the driver is handed
 *                               the same requests, byte for byte, with and without the G-010G-R
 *   t_request_create_302        CIG's Dot1agMep (302): its table carries 7 and not 9 — a Create's content read the OEM's way
 *                               (8 / 11 / 12 at their OEM positions, 9 never filled); with no device omcid's way
 *   t_request_create_dropped    the Sercomm FG1000R's 268 (attributes 9 / 10 RW) and 311 (attribute 1 RW): the content's bytes
 *                               there are not stored, both Creates answer 0 — the 311 naming ME type 1 too, which stock2's
 *                               init refuses with 1 (the type the Create no longer carries stays 0)
 *   t_request_create_lacked     (C1b) an attribute the OEM's class LACKS is in none of its Creates: CIG's 280 has 1 / 2 alone,
 *                               so under the G-010G-R a Create with omcid's 20 bytes stores CIR / PIR as sent and 3-8 (CBS,
 *                               PBS, the colour words, the meter type) stay 0 — what the traffic descriptor record holds;
 *                               with no device all eight as sent
 *
 * C2 — THE REQUEST A CLASS DOES NOT TAKE (omcid_dispatch.c action_absent; the policy slot absent_action, the class entry's
 * `actions` word; the access word WS). Every check is named "request action" (the requests: OLT frames to the daemon's MIB):
 *   t_request_action_create     the G-010G-R on its own template (the slot 2): Create 65528 #0 — an instance its template holds;
 *                               omcid's class has a Create handler, CIG's table no Create bit — answered 2, not 7, the ME
 *                               unchanged; Create 12 #0x0f01 -> 2, no ME, nothing stored, the data sync unmoved, and its Set
 *                               then -> 5 (the closure: nothing was kept); Create 45 #0x0f01 (the bit) -> 0, then of its
 *                               companion 46 #0x0f01, which the module holds (no bit) -> 2, not 7 (MecMgr's own answers)
 *   t_request_action_set        a Set of 65284 #0x0f01 after its Create (the Create bit, no Set bit) -> 2, the ME unchanged; a
 *                               Set of an instance the module lacks of that class -> 5 (the instance first); a Set of a class
 *                               with the bit -> 0
 *   t_request_action_off        the slot default (the G-010G-D: its table lacks 65528's Create too: the default policy keeps
 *                               it, 0), no device, and the G-010G-R with its class facts set aside (no word in force): each as
 *                               today, never 2
 *   t_request_action_table      a synthetic table document under a model stating the slot: Create of a class whose word lacks
 *                               Create -> 2; of one with it -> 0; a Set of what the default policy's store kept for a class
 *                               whose word lacks Set -> 2 (an instance the store answers as present is found), of an instance
 *                               nobody holds -> not 2; a hand class beside the table has no word and is never judged; THE
 *                               loader refuses a table entry without the `actions` member and a hand entry naming one
 *   t_request_action_null       (C4) the same table with 65030's word NOT READ (`actions` null): it loads, the entry in force
 *                               has no word; under the slot 2 its Create and Set are answered as with no slot at all (0, never
 *                               2 — a null read as the word 0 would answer 2 to both), and 65032's Create (its word lacks it)
 *                               2 as before
 *   t_request_access_ws         the access word WS (write + set by create, not read; the F6600P's ME 94 attribute 5): on a
 *                               synthetic class of its own a Create carries it, a Set of it is taken, a Get of it answers as a W
 *                               attribute's does (not readable); a restatement shows it so through the accessor; the export
 *                               renders WS and THE loader takes the export again
 *   t_request_action_resolve    THE DAEMON'S PATH (omcid_cfg_resolve over UCI options, as omcid resolves its configuration —
 *                               an unset list is "", never NULL): the G-010G-R by its identity and by name, with no owner
 *                               items and with an item of the custom profile's `list policy`, keeps the model's absent_action
 *                               (no item names it: an item replaces ONE slot, the layer gives the rest — W1334 §5.5 (B), part
 *                               O3); an item still replaces the slot it names; and the profile so resolved, set in force,
 *                               answers a Create of a class without the Create bit 2
 *
 * C5 — A CLASS THE STOCK ONT LACKS (omcid_dispatch.c omcid_persona_unknown; the policy slots unknown_class {default · 4 · 0} and
 * create_unknown_class {unknown_class · default · 4 · 0}). Every check is named "request unknown"; the class is FEC PM 312 #0x8001
 * outside a synthetic model's class set (omcid models it: the household ONT's case):
 *   t_request_unknown_words     create_unknown_class's words after its first are unknown_class's, in order (the C mapping)
 *   t_request_unknown_each      a Get, a Create, a Get, a Set, a Delete under unknown_class default (the module's own), 4 (each 4,
 *                               nothing made or kept, the data sync unmoved) and 0 (each 0 and nothing past the result, nothing
 *                               made or kept, the three writes counted, the ledger's as_oem); under 4 and 0 an ME of a class
 *                               outside the set is not uploaded; a class in the set keeps its own answer
 *   t_request_unknown_create    a Create then a Get under each of the 12 pairs (unknown_class x create_unknown_class, unstated
 *                               included): the Create by its own word where one is stated, the Get by unknown_class
 *   t_request_unknown_own_rule  an own rule reads the class set under unknown_class 0 (unsupported success: the household ONT's
 *                               pair) and under create_unknown_class 4 alone (unsupported refuse)
 *   t_request_unknown_items     the owner's items of the custom profile's `list policy` replace each slot (omcid_cfg_resolve)
 *
 * C6 — THE UPLOAD IS THE INSTANCES' (omcid_persona.c omcid_persona_class_denied). Checks named "request unknown: upload":
 *   t_request_unknown_upload    the synthetic rows model synth_rows (its rows document planted with not_decoded 131), the MIB on
 *                               the VEIP template: three classes outside its class set, each the module's — 7 (a row states it),
 *                               131 (not_decoded names it), 278 (neither). By name under unknown_class 4 and 0: 7 and 131
 *                               uploaded, 278 held out; chosen by its identity (the provisional rows held, the statement not
 *                               whole): 7 (rows of evidence `model`) uploaded, 131 and 278 held out; by name with every row set
 *                               aside by the owner: all three held out; with no word every one uploaded (the control). A text
 *                               model under the word: C5's t_request_unknown_each (263 held out)
 *   t_request_unknown_upload_mode  A CLASS SET PER MODE (the G-010G-D's 160 / 441): synth_rows' table planted (under another
 *                               binary's sha256) to state 7 in mode b alone; its rows state 7 with no mode. Under unknown_class
 *                               4: mode b — 7 #0 uploaded, a Get of it answered 0 by the module; mode a — 7 #0 still uploaded,
 *                               a Get of it answered 4 (the word decides the answer, the instances the upload); 278 held out
 */
#include "omcid_test.h"
#include "omcid_persona.h"
#include "omcid_library.h"
#include "omcid_cli.h"      /* omcid_core_create: the owner's mec */
#include "omcid_qos.h"      /* the traffic descriptor record (C1b's 280) */
#include "omcid_ubusapi.h"   /* omcid_mib_origin: C2's requests are the OLT's */
#include "omcid_config.h"    /* C2: a configuration naming a synthetic model, its export */
#include "omcid_profile.h"
#include "omcid_asked.h"     /* C5: the ledger reads a done-with-nothing answer as the stock ONT's own */
#include "omcid_olt.h"       /* C6: the kept OLT reset after a synthetic rows model (its modes) */
#include "../../common/omng_prof_rows.h"
#include "json/json.h"   /* the rule's reading of a compiled table document */ /*@ W1334 part T21 */
#include <stdio.h>
#include <string.h>
#include <errno.h>    /* C2: the synthetic table reader (-ENOENT, -EFBIG) */

#define RL "request layout: "

/* every class whose Create reads a layout: a registered class with a Create action (its handler parses; the owner's mec
 * composes), and every model stand-in (the default policy's store parses any class with it: omcid_accept.c acc_layout) */
static u32 layout_diffs(struct mib *m, u16 *cls_out, u16 *lay_out, u32 cap, u32 *ncmp, u32 *nsbc)
{
	u32 n = 0;
	*ncmp = *nsbc = 0;
	for (u32 i = 0; i < m->nclass + omcid_model_nclasses; i++) {
		const struct me_class *c = i < m->nclass ? m->classes[i].cls : omcid_model_classes[i - m->nclass].fallback;
		u16 l;
		if (!c || (i < m->nclass && !c->actions[OMCI_ACT_CREATE]))
			continue;
		(*ncmp)++;
		*nsbc += c->sbc_mask != 0;
		l = dp_sbc_layout(c);
		if (l == c->sbc_mask)
			continue;
		if (n < cap) {
			cls_out[n] = c->class_id;
			lay_out[n] = l;
		}
		n++;
	}
	return n;
}

static void t_request_layout_household(void)
{
	const struct omcid_library *lib = omcid_test_library();
	static struct mib m;
	u16 c[64], l[64];
	u32 ncmp, nsbc, nd, fams = 0, bad = 0;
	char t[200];
	omcid_test_persona_set(NULL);
	omcid_test_stack_set(NULL);
	mib_init(&m);
	nd = layout_diffs(&m, c, l, 64, &ncmp, &nsbc);
	snprintf(t, sizeof t, RL "no device, no family: all %u classes (%u with a set-by-create attribute) parse a Create by omcid's "
		 "own mask", ncmp, nsbc);
	expect(nd == 0 && ncmp > 150 && nsbc > 40, t);
	SAY("  " RL "no device: %u classes with a Create layout compared, %u of them with a set-by-create attribute\n", ncmp, nsbc);
	for (u32 i = 0; i < nd && i < 64; i++)
		SAY("  " RL "no device: class %u layout 0x%04x\n", c[i], l[i]);
	for (u32 k = lib ? lib->ndev : 0; lib && k < lib->n; k++) {
		const struct omcid_persona *f = &lib->p[k];
		omcid_test_stack_set(f);
		mib_init(&m);
		nd = layout_diffs(&m, c, l, 64, &ncmp, &nsbc);
		fams++;
		for (u32 i = 0; i < nd && i < 64; i++)
			SAY("  " RL "the family %s alone: class %u layout 0x%04x\n", f->name, c[i], l[i]);
		bad += nd != 0 || ncmp < 150;
	}
	snprintf(t, sizeof t, RL "each of the library's %u families alone (no device, no table document): every class omcid's own "
		 "mask", fams);
	expect(fams >= 5 && bad == 0, t);
	SAY("  " RL "%u families alone compared, %u with a difference\n", fams, bad);
	omcid_test_stack_set(NULL);
}
OMCID_UTEST(t_request_layout_household);

/*@ THE KNOWN ANSWERS of the rule below (W1334 part T21): the classes four shipped table documents change the Create layout of,
 * with the document's set-by-create set — counted by hand from the generated documents' access words (build/oem_tables,
 * gen_oem_classes.py over src/presets/oem_tables; W1334_parts/C1.md §4): an attribute worded with S is carried, one worded
 * without is not, one the OEM's class lacks is not (C1b; the accessor's rule). The rule's reading of each of these devices'
 * documents must give EXACTLY its rows; a row whose device the library does not hold (or holds on no table document) is STALE
 * and fails. Every other device on a table document is judged by the rule alone — a landing adds no row here (a row names its
 * model's own bytes: it moves with that model, W1420) */
static const struct { const char *dev; u16 cls, lay; } MODEL_LAYOUT[] = {
	/* cig_3FE49717AOCK38 (the G-010G-R) */
	{ "g010g_r", 47, 0xff80 },      /* 13 MAC learning depth: RW (omcid: RWS) */
	{ "g010g_r", 148, 0x0000 },     /* authentication security method 1: RW */
	{ "g010g_r", 160, 0x4000 },     /* 2: RWS (omcid: none) */
	{ "g010g_r", 280, 0xc000 },     /* GemTraffDesc: CIG's class has 1 / 2 alone (RWS); 3-8 lacked, so never carried (C1b) */
	{ "g010g_r", 302, 0xff30 },     /* Dot1agMep: 7 RWS, 9 RW (omcid: 7 RW, 9 RWS) */
	{ "g010g_r", 65528, 0x0000 },   /* 1-3: RW; 4 / 5 not in CIG's class: not carried (C1b) */
	/* mitrastar_100XNT0b23_4 (the Vivo GPT-2742GX4X5v6) — C3: only classes whose set-by-create mask its front end READ
	 * (libmos.so's meInfo); 276 / 299 / 300 / 302, which meInfo does not carry, say null and keep omcid's layout */
	{ "mstc_gpt2742gx4x5v6", 6, 0x0000 },
	{ "mstc_gpt2742gx4x5v6", 134, 0xf000 },   /* IP host config data 1-4: RWS (omcid's model: none; the store's stand-in) */
	{ "mstc_gpt2742gx4x5v6", 148, 0x0000 },
	/* nokia_3TN00816JJLJ25 (the G-010G-D) */
	{ "g010g_d", 148, 0x0000 },
	{ "g010g_d", 157, 0x0001 },     /* large string 16: RWS */
	{ "g010g_d", 281, 0xf200 },     /* multicast GEM IWTP 8: RW */
	{ "g010g_d", 302, 0xffb0 }, { "g010g_d", 65528, 0x0000 },
	/* sercomm_FG1000R_V1_03_30_038 (the TIM FG1000R) */
	{ "sercomm_fg1000r", 138, 0xc000 }, { "sercomm_fg1000r", 148, 0x0000 },
	{ "sercomm_fg1000r", 268, 0xfa00 },   /* GEM port network CTP 9 / 10: RW */
	{ "sercomm_fg1000r", 311, 0x0000 }, { "sercomm_fg1000r", 65528, 0x0000 },
};

/*@ W1334 part T21: THE RULE'S READING of a device's compiled table document (build/oem_tables/<sha256>.json beside the library)
 * — read here by JSON, never through the loader's class table or the accessor. With no OLT identified the mode in force is the
 * document's first mode that states no `when` (none when the document has no modes); a class's entry is its FIRST in the
 * document's order that holds there (no `mode` or that mode; no `when`: no OLT release is known). An entry stated unknown
 * (`known` false) gives omcid's layout; one that REPLACES omcid's class is a class of its own (its record's layout: the class
 * the MIB registers then is it, omcid's own stand-in is no fact of it) — the compared class keeps its own mask. Under an entry, attribute n of the compared class: worded with S — carried; worded
 * without S — not; named without a word (not read, C3) — the class's own; in the entry's `not_read` (a list that is not whole
 * did not read it, W1427 V1 part M20) — the class's own; not named otherwise, or in the entry's `absent` (the OEM's class lacks
 * it, C1b) — not carried. No entry: the class's own */
struct lm_doc {
	char buf[OMCID_LIB_TABLE_TEXT_MAX + 1u];
	struct jv classes;
	char mode[32];
};
static bool lm_load(struct lm_doc *x, const struct omcid_persona *d, const char *lf)
{
	const char *sl = strrchr(lf, '/');
	char path[512];
	int k = snprintf(path, sizeof path, "%.*soem_tables/", sl ? (int)(sl - lf + 1) : 0, lf);
	struct jv doc, ms, m, w;
	struct jit it;
	long len;
	for (u32 b = 0; b < 32u; b++)
		k += snprintf(path + k, sizeof path - (size_t)k, "%02x", d->oem_sha[b]);
	snprintf(path + k, sizeof path - (size_t)k, ".json");
	x->mode[0] = 0;
	len = omcid_test_lib_read(NULL, path, x->buf, sizeof x->buf);
	if (len <= 0 || !jv_strict(x->buf, (u32)len, 32, true, &doc) || !jv_get(doc, "classes", &x->classes) ||
	    !jv_is(x->classes, '['))
		return false;
	if (jv_get(doc, "modes", &ms) && jit_start(ms, &it))
		while (jit_next(&it, NULL, &m))
			if (!jv_get(m, "when", &w)) {
				(void)jv_get_str(m, "name", x->mode, sizeof x->mode);
				break;
			}
	return true;
}
/* AN ENTRY WITHOUT `attrs` states nothing of the attribute set — its front end did not read it (the table's
 * `attrs: null`, compiled to an entry with no member; `[]` = the class shows no attribute): the module's own class stands
 * (gen_oem_classes.py "the list"; the loader takes such an entry of a class omcid models — omcid_library.c one_class only_acc,
 * part M16). *unlisted (may be NULL) = the entry in force is one. *kept (may be NULL; part M20's fix) = the set-by-create
 * attributes of the class's own the entry in force leaves NOT READ (its `not_read`): the reading keeps them carried */ /*@ W1334 part T29 */
static u16 lm_layout(const struct lm_doc *x, const struct me_class *c, bool *unlisted, u16 *kept)
{
	struct jv e, a, v;
	struct jit it, jt;
	u16 have = 0, on = 0, off = 0, absent = 0, mine = 0, unread = 0;
	bool found = false, listed;
	(void)jit_start(x->classes, &it);
	while (!found && jit_next(&it, NULL, &e)) {
		char m[32] = "";
		if (jv_get_s64(e, "class", -1) != c->class_id || jv_get(e, "when", &v))
			continue;
		found = !jv_get_str(e, "mode", m, sizeof m) || (x->mode[0] && !strcmp(m, x->mode));
	}
	if (unlisted)
		*unlisted = false;
	if (kept)
		*kept = 0;
	if (!found || (jv_get(e, "known", &v) && jv_is(v, 'f')) || (jv_get(e, "replaces", &v) && jv_is(v, 't')))
		return c->sbc_mask;
	listed = jv_get(e, "attrs", &a);
	if (unlisted)
		*unlisted = !listed;
	if (listed && jit_start(a, &jt))
		while (jit_next(&jt, NULL, &v)) {
			s64 n = jv_get_s64(v, "n", 0);
			char w[8] = "";
			u16 bit = n >= 1 && n <= 16 ? (u16)(0x8000u >> (n - 1)) : 0u;
			have |= bit;
			if (!jv_get_str(v, "access", w, sizeof w))
				continue;   /* not read: the class's own */
			if (strchr(w, 'S'))
				on |= bit;
			else
				off |= bit;
		}
	if (jv_get(e, "absent", &a) && jit_start(a, &jt))
		while (jit_next(&jt, NULL, &v)) {
			s64 n = -1;
			if (jv_s64(v, &n) && n >= 1 && n <= 16)
				absent |= (u16)(0x8000u >> (n - 1));
		}
	/*@ (W1427 V1, part M20) an attribute in the entry's `not_read` — a list that is not whole did not name it because its front
	 * end did not read it — is the class's own: never absent */
	if (jv_get(e, "not_read", &a) && jit_start(a, &jt))
		while (jit_next(&jt, NULL, &v)) {
			s64 n = -1;
			if (jv_s64(v, &n) && n >= 1 && n <= 16)
				unread |= (u16)(0x8000u >> (n - 1));
		}
	for (u8 i = 0; i < c->nattr; i++) {
		u16 bit = omci_attr_bit(c->attrs[i].number);
		mine |= bit;
		/* (an attribute a LISTED set leaves out is absent, but one it did not read; an unlisted entry leaves none) */
		if (listed && !(have & bit) && !(unread & bit))   /* request-mutant:lm_not_read */
			absent |= bit;
	}
	if (kept)
		*kept = (u16)(unread & c->sbc_mask & mine);
	return (u16)(((c->sbc_mask | on) & ~off & ~absent) & mine);
}

/* the rule on ONE synthetic library (its compiled index lib, its templates tmpl): every device on a table document measured as
 * t_request_layout_models measures a shipped one. r: dev the devices on a table document, unread their documents not read,
 * bad the classes whose layout is not the rule's reading; nun the classes (with a Create) whose entry in force states no
 * attribute list and unbad those not on omcid's own layout; nnr the classes whose entry in force leaves a set-by-create
 * attribute of omcid's class not read and nrbad those whose layout does not carry it */
struct lm_syn {
	bool loaded;
	u32 dev, unread, bad, nun, unbad, nnr, nrbad;
};
static void lm_synthetic(struct lm_doc *doc, struct mib *m, const char *lib, const char *tmpl, struct lm_syn *r)
{
	const struct omcid_library *sl = omcid_library_refresh(lib, tmpl, NULL, omcid_test_lib_read, NULL, NULL);
	memset(r, 0, sizeof *r);
	r->loaded = sl && sl->loaded;
	for (u32 k = 0; r->loaded && k < sl->ndev; k++) {
		const struct omcid_persona *d = &sl->p[k];
		if (!d->oem_id)
			continue;
		r->dev++;
		if (!lm_load(doc, d, lib)) {
			r->unread++;
			continue;
		}
		omcid_test_persona_set(d);
		mib_init(m);
		for (u32 i = 0; i < m->nclass + omcid_model_nclasses; i++) {
			const struct me_class *x = i < m->nclass ? m->classes[i].cls : omcid_model_classes[i - m->nclass].fallback;
			bool un = false;
			u16 got, want, kept = 0;
			if (!x || (i < m->nclass && !x->actions[OMCI_ACT_CREATE]))
				continue;
			got = dp_sbc_layout(x);
			want = lm_layout(doc, x, &un, &kept);
			r->bad += got != want;
			if (got != want)
				SAY("  " RL "%s %s: class %u layout 0x%04x, the rule's reading of its document 0x%04x\n", lib, d->name,
				    x->class_id, got, want);
			if (un) {
				r->nun++;
				r->unbad += got != x->sbc_mask;
			}
			if (kept) {
				r->nnr++;
				r->nrbad += (got & kept) != kept;
			}
		}
		omcid_test_persona_set(NULL);
	}
	if (!r->loaded)
		SAY("  " RL "%s: the library NOT LOADED\n", lib);
	omcid_test_lib_sweep();
}

static void t_request_layout_models(void)
{
	static struct lm_doc doc;
	const struct omcid_library *lib = omcid_test_library();
	static struct mib m;
	static bool row_seen[ARRAY_LEN(MODEL_LAYOUT)];
	u16 c[64], l[64];
	u32 ncmp, nsbc, nd, ndev = 0, unread = 0, plain = 0, bad_plain = 0, kdev = 0, kbad = 0, stale = 0;
	struct lm_syn sr, nw;
	char t[300];
	memset(row_seen, 0, sizeof row_seen);
	for (u32 k = 0; lib && k < lib->ndev; k++) {
		const struct omcid_persona *d = &lib->p[k];
		u16 cc[96], cl[96];
		u32 nch = 0, nrows = 0, bad = 0, i, j;
		bool ok = true;
		omcid_test_persona_set(d);
		mib_init(&m);
		for (j = 0; j < ARRAY_LEN(MODEL_LAYOUT); j++)
			nrows += !strcmp(MODEL_LAYOUT[j].dev, d->name);
		if (!d->oem_id) {
			nd = layout_diffs(&m, c, l, 64, &ncmp, &nsbc);
			plain++;
			bad_plain += nd != 0 || nrows != 0;
			continue;
		}
		ndev++;
		if (!lm_load(&doc, d, omcid_test_lib_file())) {
			unread++;
			SAY("  " RL "%s: its compiled document (%s) NOT READ\n", d->name, d->oem_id);
			continue;
		}
		/* EVERY class a Create reads a layout of (as layout_diffs walks them): the accessor's layout IS the rule's reading; the
		 * classes the rule says the document changes, each once (a class compared twice — its group class and its stand-in —
		 * must give one set) */
		ncmp = 0;
		for (i = 0; i < m.nclass + omcid_model_nclasses; i++) {
			const struct me_class *x = i < m.nclass ? m.classes[i].cls : omcid_model_classes[i - m.nclass].fallback;
			u16 got, want;
			if (!x || (i < m.nclass && !x->actions[OMCI_ACT_CREATE]))
				continue;
			ncmp++;
			got = dp_sbc_layout(x);
			want = lm_layout(&doc, x, NULL, NULL);
			if (got != want) {
				bad++;
				SAY("  " RL "%s: class %u layout 0x%04x, the rule's reading of its document 0x%04x\n", d->name, x->class_id,
				    got, want);
			}
			if (want == x->sbc_mask)
				continue;
			for (j = 0; j < nch && cc[j] != x->class_id; j++)
				;
			if (j < nch) {
				bad += cl[j] != want;
				continue;
			}
			if (nch < ARRAY_LEN(cc)) {
				cc[nch] = x->class_id;
				cl[nch] = want;
			}
			nch++;
		}
		/* THE KNOWN ANSWERS: a device with hand rows — the rule's changed classes are EXACTLY its rows, each with its set */
		if (nrows) {
			u32 miss = 0;
			kdev++;
			for (j = 0; j < ARRAY_LEN(MODEL_LAYOUT); j++) {
				if (strcmp(MODEL_LAYOUT[j].dev, d->name))
					continue;
				row_seen[j] = true;
				for (i = 0; i < nch && i < ARRAY_LEN(cc) && !(cc[i] == MODEL_LAYOUT[j].cls && cl[i] == MODEL_LAYOUT[j].lay); i++)
					;
				if (i == nch || i == ARRAY_LEN(cc)) {
					miss++;
					SAY("  " RL "%s: hand row class %u 0x%04x not the rule's reading\n", d->name, MODEL_LAYOUT[j].cls,
					    MODEL_LAYOUT[j].lay);
				}
			}
			kbad += miss || nch != nrows;
			if (nch != nrows)
				SAY("  " RL "%s: the rule reads %u changed classes, its hand rows %u\n", d->name, nch, nrows);
		}
		ok = !bad && nch <= ARRAY_LEN(cc) && ncmp > 150;
		snprintf(t, sizeof t, RL "%s (table document %s): every class's Create layout is the rule's reading of its document — "
			 "the %u classes it changes, each with the document's set; every other class omcid's", d->name, d->oem_id, nch);
		expect(ok, t);
		SAY("  " RL "%s: %u classes compared, %u the document changes%s\n", d->name, ncmp, nch,
		    nrows ? " (its hand rows: the known answers)" : "");
	}
	for (u32 j = 0; j < ARRAY_LEN(MODEL_LAYOUT); j++)
		if (!row_seen[j]) {
			stale++;
			SAY("  " RL "hand row %s class %u: STALE — no device of that name on a table document\n", MODEL_LAYOUT[j].dev,
			    MODEL_LAYOUT[j].cls);
		}
	snprintf(t, sizeof t, RL "each of the %u devices built on a shipped table document (as the library holds them) measured "
		 "against its own document", ndev);
	expect(ndev >= 1 && !unread, t);
	snprintf(t, sizeof t, RL "the rule's known answers: on %u devices its reading of the document gives exactly their %u hand "
		 "rows (no row stale)", kdev, (unsigned)ARRAY_LEN(MODEL_LAYOUT));
	expect(kdev >= 1 && !kbad && !stale, t);
	snprintf(t, sizeof t, RL "the %u devices with no table document: every class omcid's own mask", plain);
	expect(plain >= 1 && bad_plain == 0, t);
	SAY("  " RL "%u devices without a table document compared, %u with a difference\n", plain, bad_plain);
	omcid_test_persona_set(NULL);
	/* THE SAME RULE ON THE SYNTHETIC LIBRARY (src/presets/test/compiled), whose table documents hold what no
	 * shipped one need hold — an entry WITHOUT `attrs` of a class omcid models, with a Create (synth_tables_nd: 268): every
	 * device on a table document measured as above, and each such class's layout omcid's own (the known answer: the reading
	 * of an unlisted entry is "not read", never "no attribute"); at least one such class met, or the fixture lost its subject */ /*@ W1334 part T29 */
	lm_synthetic(&doc, &m, "src/presets/test/compiled/personas.json", "src/presets/test/lib_rows/persona/", &sr);
	snprintf(t, sizeof t, RL "the synthetic library's %u devices on a table document: every class's Create layout is the "
		 "rule's reading of its document; an entry without an attribute list (%u class(es) with a Create) keeps omcid's "
		 "own layout", sr.dev, sr.nun);
	expect(sr.loaded && sr.dev >= 1 && !sr.unread && !sr.bad && sr.nun >= 1 && !sr.unbad, t);
	/*@ W1334 part M20's fix (W1427 V1; its second reader's F2): THE SAME RULE ON A DOCUMENT WHOSE LISTS ARE NOT WHOLE — the
	 * not-whole test library (src/presets/test/lib_not_whole, attrs_whole false), compiled by the real compiler at build time
	 * (build/lib_not_whole: src/presets/tool.mk; never committed compiled): its 171 lists 1-5 and 8, so the compiled entry
	 * carries not_read [6, 7] and attribute 7, set by omcid's Create, is the class's own — carried, never absent. At least one
	 * class whose entry leaves a set-by-create attribute not read is met, or the fixture lost its subject */
	lm_synthetic(&doc, &m, "build/lib_not_whole/personas.json", "src/presets/test/lib_rows/persona/", &nw);
	snprintf(t, sizeof t, RL "the not-whole test library's %u devices on a table document: every class's Create layout is the "
		 "rule's reading of its document; %u class(es) whose entry leaves a set-by-create attribute not read keep omcid's "
		 "set-by-create there", nw.dev, nw.nnr);
	expect(nw.loaded && nw.dev >= 1 && !nw.unread && !nw.bad && nw.nnr >= 1 && !nw.nrbad, t);
}
OMCID_UTEST(t_request_layout_models);

/* one step's driver requests (the capture's log, emptied after it: the fake rows stay) */
struct steplog {
	u32 n, total;
	struct cap_ev ev[ARRAY_LEN(((struct cap *)0)->ev)];
};
static void take(struct cap *c, struct steplog *s)
{
	if (s) {
		s->n = c->n;
		s->total = c->total;
		memcpy(s->ev, c->ev, sizeof s->ev);
	}
	c->n = c->total = 0;
}

/* the bridge chain of t_bridge_47_gem (omcid_test.c): a GEM pair, a bridge learning on, then a bridge port of the GEM IWTP whose
 * Create content is c47 (14 B: attributes 1-9 then 13); the capture holds the 47 Create's requests alone, and logs (NULL = none)
 * each step's: [0] the GEM pair, [1] the bridge, [2] the bridge port. Returns the 47 Create's result; *me47 = the ME */
static u8 bridge_chain(struct omci_ctx *ctx, struct mib *mib, struct cap *cap, const u8 *c47, struct me **me47,
		       struct steplog *logs)
{
	u8 rsp[OMCI_FRAME_MAX], c[32], res = 0xff;
	struct omci_msg r;
	mk_gem_pair(ctx, mib, cap, 5, 0x0140, 9);
	take(cap, logs ? &logs[0] : NULL);
	msbp_content(c, 1, 1, 0, 0, 0);   /* learning on, port bridging on, the bridge's depth 0 */
	xfer(ctx, mib, 0x50, OMCI_ACT_CREATE, 45, 1, c, 17, rsp, &r);
	take(cap, logs ? &logs[1] : NULL);
	memset(&r, 0, sizeof r);
	if (xfer(ctx, mib, 0x51, OMCI_ACT_CREATE, 47, 0x0101, c47, 14, rsp, &r) == 0 && r.content_len)
		res = r.content[0];
	*me47 = mib_me_find(mib, 47, 0x0101);
	if (logs) {
		logs[2].n = cap->n;
		logs[2].total = cap->total;
		memcpy(logs[2].ev, cap->ev, sizeof logs[2].ev);
	}
	return res;
}

/* 1 = a learning-limit row of the bridge port carrying `limit` is among the captured requests, 0 = it is not — read over every
 * request issued: a log that overflowed (or holds nothing) is a BROKEN PROBE, -1, which neither "written" nor "not written"
 * accepts */
static int ll_written(const struct cap *cap, u32 limit)
{
	if (cap->total > ARRAY_LEN(cap->ev) || !cap->total) {
		SAY("  " RL "BROKEN PROBE: %u requests issued, %u captured\n", cap->total, cap->n);
		return -1;
	}
	for (u32 i = 0; i < cap->n; i++)
		if (cap->ev[i].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET && ev_tbl(cap, i)->id == OMCID_GPE_TBL_LEARNING_LIMIT &&
		    gte_get(ev_tbl(cap, i), LL_LEARNING_LIMIT) == limit)
			return 1;
	return 0;
}

static void t_request_create_47(void)
{
	static struct mib mib;
	static struct cap cap;
	struct omci_ctx ctx;
	struct me *m = NULL;
	u8 c[14], res;
	mbpcd_content(c, 1, 5, 5, 4);   /* bridge 1, port 1, GEM IWTP 5, encapsulation 1, attribute 13 = 04 (the ISAM's byte 14) */
	omcid_test_persona_set(omcid_persona_find("g010g_r"));
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	res = bridge_chain(&ctx, &mib, &cap, c, &m, NULL);
	expect(res == OMCI_MR_OK && m && !memcmp(m->data, c, 13) && m->data[23] == 0,
	       RL "the G-010G-R, the ISAM's ME 47 Create: attributes 1-9 as sent, attribute 13 stored 00 (CIG's table words it RW; "
	       "MecMgr's upload holds 00)");
	expect(res == OMCI_MR_OK && ll_written(&cap, 4) == 0 &&
	       rowget(&cap, OMCID_GPE_TBL_LEARNING_LIMIT, 0, LL_LEARNING_LIMIT) == 0x3ff,
	       RL "the G-010G-R: no learning limit of 4 reaches the driver — the bridge port's row says 0x3ff (no limit), as the "
	       "stock ONT does with 00");
	omcid_test_persona_set(NULL);
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	m = NULL;
	res = bridge_chain(&ctx, &mib, &cap, c, &m, NULL);
	if (!(res == OMCI_MR_OK && m && m->data[23] == 4 && ll_written(&cap, 4) == 1))
		SAY("  " RL "47 no device: result %u, attribute 13 %u, a limit of 4 written %d, the row %#x, %u requests\n", res,
		    m ? m->data[23] : 0xffu, ll_written(&cap, 4), rowget(&cap, OMCID_GPE_TBL_LEARNING_LIMIT, 0, LL_LEARNING_LIMIT),
		    cap.total);
	expect(res == OMCI_MR_OK && m && !memcmp(m->data, c, 13) && m->data[23] == 4 && ll_written(&cap, 4) == 1 &&
	       rowget(&cap, OMCID_GPE_TBL_LEARNING_LIMIT, 0, LL_LEARNING_LIMIT) == 4,
	       RL "no device, the same Create: attribute 13 stored 04 and the bridge port learns at most 4 addresses (omcid's layout)");
}
OMCID_UTEST(t_request_create_47);

static void t_request_set_aside(void)
{
	static struct mib mib;
	static struct cap cap;
	struct omci_ctx ctx;
	struct me *m = NULL;
	u8 c[14], res;
	mbpcd_content(c, 1, 5, 5, 4);
	omcid_test_persona_set(omcid_persona_find("g010g_r"));
	omcid_test_rows_set(OMNG_PROW_SWITCH, "-model.classes");
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	res = bridge_chain(&ctx, &mib, &cap, c, &m, NULL);
	expect(res == OMCI_MR_OK && m && m->data[23] == 4 && ll_written(&cap, 4) == 1,
	       RL "the G-010G-R with its class facts set aside (-device.classes): no table document in force, the ISAM's 47 Create "
	       "stores attribute 13 = 04 and limits learning to 4 (omcid's layout)");
	omcid_test_rows_set(OMNG_PROW_SWITCH, NULL);
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_request_set_aside);

/* a 302 image whose set-by-create attributes of either layout all hold distinct bytes: 1 0x0101, 2 0x02, 3 0x0303, 4 0x0404,
 * 5 0x05, 6 0x0606, 7 0x07, 8 0x08, 9 0x09..0x10, 11 0x11, 12 0x12 */
static void t_request_mec_302(void)
{
	static struct mib mib;
	static struct cap cap;
	static u8 img[OMCID_ME_DATA_MAX];
	struct omci_ctx ctx;
	const struct me *m;
	static const u8 attrs[] = { 1, 2, 3, 4, 5, 6, 8, 9, 11, 12 };   /* (7 and 13 / 14: the init's own values) */
	for (int dev = 0; dev < 2; dev++) {
		const struct me_class *k;
		bool same = true;
		int rc;
		omcid_test_persona_set(dev ? omcid_persona_find("g010g_r") : NULL);
		mib_init(&mib);
		cap_ctx(&ctx, &mib, &cap);
		k = mib_class_lookup(&mib, 302);
		memset(img, 0, sizeof img);
		for (u8 i = 0; k && i < k->nattr; i++)
			for (u8 b = 0; b < k->attrs[i].size; b++)
				img[k->attrs[i].offset + b] = (u8)(k->attrs[i].number == 9 ? 0x09 + b : k->attrs[i].number);
		rc = omcid_core_create(&ctx, &mib, 302, 2, OMCID_MECREATE_ACTIVE, img);
		m = mib_me_find(&mib, 302, 2);
		for (u8 a = 0; m && k && a < sizeof attrs; a++)
			for (u8 i = 0; i < k->nattr; i++)
				if (k->attrs[i].number == attrs[a])
					same &= !memcmp(m->data + k->attrs[i].offset, img + k->attrs[i].offset, k->attrs[i].size);
		expect(rc == 0 && m && same, dev ? RL "the G-010G-R, the owner's mec of a 302: the request composed in CIG's layout, every "
		       "attribute stored as the image holds it" : RL "no device, the owner's mec of a 302: every attribute as the image");
	}
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_request_mec_302);

static void t_request_refusal(void)
{
	static struct mib mib;
	static struct cap cap;
	struct omci_ctx ctx;
	u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	/* C3: a class whose READ layout the validator refuses — CIG's 65528 (libmib's olt_acc, read: 1-3 RW, 4 / 5 not in its
	 * class; no set-by-create attribute) under the G-010G-R, through the class (a request that is not the OLT's: the policy slot
	 * absent_action is the OLT's path). omcid's layout 1-5; under the device the ME then holds 0 in 2 (an enumeration of
	 * { 2, 1 }). The ids: omcid's own loop-detection class takes instance 0 alone (ld_init), the G-010G-R's template holds
	 * 65528 #0 — so #0 with no device, #1 under it (its store-only class) */
	static const u8 c65528[12] = { 'O', 'P', 'E', 'R', 0x00, 0x02, 0x00, 0x01, 0x00, 0x01, 0x00, 0x01 };   /* 1 operator id,
								       * 2 loop detection 2, 3 port down 1, 4 message frequency 1, 5 recovery 1 */
	static const struct { const char *dev; u16 cls, inst_none, inst_dev; const u8 *c; u32 n; u16 carried_not; } CASES[] = {
		{ "g010g_r", 65528, 0, 1, c65528, sizeof c65528, 0xf800 },
	};
	char t[240];
	for (u32 i = 0; i < ARRAY_LEN(CASES); i++)
		for (int dev = 0; dev < 2; dev++) {
			u8 res;
			u16 mask;
			omcid_test_persona_set(dev ? omcid_persona_find(CASES[i].dev) : NULL);
			mib_init(&mib);
			cap_ctx(&ctx, &mib, &cap);
			cap.fake = true;
			memset(&r, 0, sizeof r);
			res = xfer(&ctx, &mib, (u16)(0x80 + 2 * i + (u32)dev), OMCI_ACT_CREATE, CASES[i].cls,
				   dev ? CASES[i].inst_dev : CASES[i].inst_none, CASES[i].c, CASES[i].n, rsp, &r) == 0 && r.content_len ?
				   r.content[0] : 0xff;
			mask = r.content_len >= 3 ? get_be16(r.content + 1) : 0;
			if (!dev) {
				snprintf(t, sizeof t, RL "no device, a %u Create with valid set-by-create values: answered 0 (got %u, mask %#06x)",
					 CASES[i].cls, res, mask);
				expect(res == OMCI_MR_OK, t);
			} else {
				/* refused by its validator (the probe sees the refusal), and the refusal never 3 naming what was not carried */
				snprintf(t, sizeof t, RL "%s, the same %u Create: refused by the class's validator (1), never 3 naming "
					 "attributes its content did not carry (got %u, mask %#06x)", CASES[i].dev, CASES[i].cls, res, mask);
				expect(res == OMCI_MR_PROC_ERR && !(mask & CASES[i].carried_not), t);
				SAY("  " RL "%s, %u Create: result %u, mask %#06x\n", CASES[i].dev, CASES[i].cls, res, mask);
			}
		}
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_request_refusal);

/*@ C3 (W1410): MitraStar's Dot1ag MD (299) and MA (300) are classes its libmos.so meInfo does not carry — its front end READ no
 * set-by-create mask for them, so the table document says null and the restated class takes omcid's set-by-create attributes.
 * A Create of each with valid values in omcid's layout is taken and stores every one as sent, with the device as with none
 * (before C3 the document said false: the Create carried nothing and the validator refused the zeros, 1 — C1b §3) */
static void t_request_create_unread(void)
{
	static struct mib mib;
	static struct cap cap;
	struct omci_ctx ctx;
	u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	static const u8 c299[4] = { 1, 1, 1, 1 };               /* 1 MD level 1, 2 MD name format 1, 5 MHF creation 1, 6 sender id
								  * permission 1 */
	static const u8 c300[6] = { 0x00, 0x01, 1, 0, 1, 1 };   /* 1 MD pointer (the 299 #1 above), 2 MA name format 1, 5 CCM
								  * interval 0, 7 MHF creation 1, 8 sender id permission 1 */
	char t[240];
	for (int dev = 0; dev < 2; dev++) {
		omcid_test_persona_set(dev ? omcid_persona_find("mstc_gpt2742gx4x5v6") : NULL);
		mib_init(&mib);
		cap_ctx(&ctx, &mib, &cap);
		cap.fake = true;
		for (int k = 0; k < 2; k++) {
			const u16 cls = k ? 300 : 299;
			const u8 *c = k ? c300 : c299;
			const u32 n = k ? sizeof c300 : sizeof c299;
			const struct me *m;
			u8 res = 0xff;
			u16 lay = 0;
			u32 cur = 0;
			bool same = true;
			memset(&r, 0, sizeof r);
			if (xfer(&ctx, &mib, (u16)(0x90 + 2 * dev + k), OMCI_ACT_CREATE, cls, 1, c, n, rsp, &r) == 0 && r.content_len)
				res = r.content[0];
			m = mib_me_find(&mib, cls, 1);
			if (m && m->cls) {
				lay = dp_sbc_layout(m->cls);
				/* every set-by-create attribute of the layout in force, in attribute order, as the content holds it */
				for (u8 i = 0; i < m->cls->nattr; i++)
					if (lay & omci_attr_bit(m->cls->attrs[i].number)) {
						same &= cur + m->cls->attrs[i].size <= n &&
							!memcmp(m->data + m->cls->attrs[i].offset, c + cur, m->cls->attrs[i].size);
						cur += m->cls->attrs[i].size;
					}
			}
			snprintf(t, sizeof t, RL "%s, a %u Create with valid values in omcid's layout: answered 0, the layout omcid's "
				 "own (%#06x), every set-by-create attribute stored as sent (got %u, layout %#06x)",
				 dev ? "mstc_gpt2742gx4x5v6 (its table's set-by-create not read)" : "no device", cls,
				 m && m->cls ? m->cls->sbc_mask : 0u, res, lay);
			expect(res == OMCI_MR_OK && m && m->cls && lay == m->cls->sbc_mask && lay && cur == n && same, t);
			if (dev && m && m->cls) {   /* what the ME holds, attribute by attribute (a long one: its first bytes, z = all 0) */
				char line[400];
				u32 o = (u32)snprintf(line, sizeof line, "  " RL "mstc_gpt2742gx4x5v6, %u #1 after the Create:", cls);
				for (u8 i = 0; i < m->cls->nattr && o < sizeof line - 40; i++) {
					const struct me_attr *a = &m->cls->attrs[i];
					bool z = true;
					for (u8 b = 0; b < a->size; b++)
						z &= m->data[a->offset + b] == 0;
					o += (u32)snprintf(line + o, sizeof line - o, " %u%s=", a->number, lay & omci_attr_bit(a->number) ? "S" : "");
					if (z && a->size > 2)
						o += (u32)snprintf(line + o, sizeof line - o, "z%u", a->size);
					else
						for (u8 b = 0; b < a->size && b < 4; b++)
							o += (u32)snprintf(line + o, sizeof line - o, "%02x", m->data[a->offset + b]);
				}
				SAY("%s\n", line);
			}
		}
	}
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_request_create_unread);

static void t_request_create_agree(void)
{
	static struct mib mib;
	static struct cap cap;
	static struct steplog a[3], b[3];
	static const char *const STEP[3] = { "268 + 266", "45", "47" };
	struct omci_ctx ctx;
	struct me *m = NULL;
	u8 c[14], ra, rb;
	bool all = true;
	char t[200];
	mbpcd_content(c, 1, 5, 5, 0);   /* attribute 13 = 0: the two layouts read the same values */
	for (int dev = 0; dev < 2; dev++) {
		omcid_test_persona_set(dev ? omcid_persona_find("g010g_r") : NULL);
		mib_init(&mib);
		cap_ctx(&ctx, &mib, &cap);
		cap.fake = true;
		*(dev ? &rb : &ra) = bridge_chain(&ctx, &mib, &cap, c, &m, dev ? b : a);
	}
	omcid_test_persona_set(NULL);
	for (u32 s = 0; s < 3; s++) {
		/* every request of the step captured on both sides (a log that overflowed is a BROKEN PROBE, not a difference) */
		bool same = a[s].total && a[s].total <= ARRAY_LEN(a[s].ev) && a[s].total == b[s].total && a[s].n == b[s].n;
		for (u32 i = 0; same && i < a[s].n; i++)
			same = a[s].ev[i].cmd == b[s].ev[i].cmd && a[s].ev[i].size == b[s].ev[i].size &&
			       !memcmp(a[s].ev[i].buf, b[s].ev[i].buf, sizeof a[s].ev[i].buf);
		if (!same)
			SAY("  " RL "agree, %s: %u / %u requests issued (%u / %u captured)\n", STEP[s], a[s].total, b[s].total, a[s].n,
			    b[s].n);
		all &= same;
	}
	snprintf(t, sizeof t, RL "where the layouts agree (268 + 266: %u requests, 45: %u, a 47 whose attribute 13 is 0: %u) the driver "
		 "is handed the same requests with the G-010G-R as with no device, byte for byte", a[0].total, a[1].total, a[2].total);
	expect(ra == OMCI_MR_OK && rb == OMCI_MR_OK && all, t);
	SAY("  " RL "agree: %u + %u + %u requests compared\n", a[0].total, a[1].total, a[2].total);
}
OMCID_UTEST(t_request_create_agree);

/* ME 302's Create content in CIG's layout: 1 L2 pointer, 2 L2 type, 3 MA pointer, 4 MEP id, 5 MEP control, 6 primary VLAN,
 * 7 administrative state, 8 priority, 11 ETH AIS control, 12 fault alarm threshold (17 B) */
static const u8 MEP_CIG[17] = { 0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x05, 0x02, 0x00, 0x64, 0x00, 0x05, 0x03, 0x04 };

static void t_request_create_302(void)
{
	static struct mib mib;
	static struct cap cap;
	struct omci_ctx ctx;
	u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	const struct me *m;
	static const u8 zero[8];
	omcid_test_persona_set(omcid_persona_find("g010g_r"));
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	memset(&r, 0, sizeof r);
	m = xfer(&ctx, &mib, 0x60, OMCI_ACT_CREATE, 302, 1, MEP_CIG, sizeof MEP_CIG, rsp, &r) == 0 && r.content_len &&
	    r.content[0] == OMCI_MR_OK ? mib_me_find(&mib, 302, 1) : NULL;
	expect(m && !memcmp(m->data, MEP_CIG, 10) && m->data[11] == 0x05 && !memcmp(m->data + 12, zero, 8) && m->data[44] == 0x03 &&
	       m->data[45] == 0x04,
	       RL "the G-010G-R, a Dot1agMep (302) Create: 1-6 as sent, 8 (priority) the 12th byte, 11 / 12 the 13th / 14th, 9 (egress "
	       "id, RW in CIG's table) not filled");
	omcid_test_persona_set(NULL);
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	memset(&r, 0, sizeof r);
	m = xfer(&ctx, &mib, 0x61, OMCI_ACT_CREATE, 302, 1, MEP_CIG, sizeof MEP_CIG, rsp, &r) == 0 && r.content_len &&
	    r.content[0] == OMCI_MR_OK ? mib_me_find(&mib, 302, 1) : NULL;
	expect(m && !memcmp(m->data, MEP_CIG, 10) && m->data[11] == 0x00 && m->data[12] == 0x05 && m->data[13] == 0x03 &&
	       m->data[14] == 0x04,
	       RL "no device, the same content: omcid's layout (7 is not set by create there): 8 the 11th byte, 9 from the 12th");
}
OMCID_UTEST(t_request_create_302);

/* a GEM port network CTP's Create content (attributes 1-5, 7, 9, 10: 14 B) with key ring 1; a multicast subscriber monitor's
 * naming ME type 1 (an 802.1p mapper) */
static void t_request_create_dropped(void)
{
	static struct mib mib;
	static struct cap cap;
	struct omci_ctx ctx;
	u8 rsp[OMCI_FRAME_MAX], c[16];
	struct omci_msg r;
	const struct me *m;
	for (int dev = 0; dev < 2; dev++) {
		u8 res;
		omcid_test_persona_set(dev ? omcid_persona_find("sercomm_fg1000r") : NULL);
		mib_init(&mib);
		cap_ctx(&ctx, &mib, &cap);
		cap.fake = true;
		mk_gem_pair(&ctx, &mib, &cap, 5, 0x0140, 9);   /* (the T-CONT, the scheduler and the queues the CTP needs) */
		memset(c, 0, sizeof c);
		set_be16(c, 0x0141); set_be16(c + 2, 1); c[4] = 3;
		set_be16(c + 5, 0xffff); set_be16(c + 7, 0xffff); set_be16(c + 9, 0xffff); set_be16(c + 11, 0xffff);
		c[13] = 1;
		memset(&r, 0, sizeof r);
		m = xfer(&ctx, &mib, 0x70, OMCI_ACT_CREATE, 268, 6, c, 14, rsp, &r) == 0 && r.content_len ? mib_me_find(&mib, 268, 6) : NULL;
		res = r.content_len ? r.content[0] : 0xff;
		if (!dev)
			expect(m && res == OMCI_MR_OK && get_be16(m->data + 13) == 0xffff && m->data[15] == 1,
			       RL "no device, a 268 Create: the downstream traffic descriptor pointer and the key ring stored as sent");
		else
			expect(m && res == OMCI_MR_OK && get_be16(m->data + 13) == 0 && m->data[15] == 0 && !memcmp(m->data, c, 7),
			       RL "the Sercomm FG1000R, the same Create: answered 0, 9 / 10 not stored (RW in Sercomm's table), 1-5 as sent");
		if (m == NULL || res != OMCI_MR_OK)
			SAY("  " RL "268 Create (%s): result %u\n", dev ? "sercomm_fg1000r" : "no device", res);
		{
			struct me *bp = mib_me_create(&mib, 47, 3, NULL);   /* the bridge port 311's init looks up */
			u8 c311[1] = { 1 };
			if (bp)
				bp->data[3] = 1;
			memset(&r, 0, sizeof r);
			res = xfer(&ctx, &mib, 0x71, OMCI_ACT_CREATE, 311, 3, c311, 1, rsp, &r) == 0 && r.content_len ? r.content[0] : 0xff;
			m = mib_me_find(&mib, 311, 3);
			if (!dev)
				expect(res == OMCI_MR_PROC_ERR && !m, RL "no device, a 311 Create naming ME type 1: answered 1 (stock2's init "
				       "refuses a type other than 0), no ME");
			else
				expect(res == OMCI_MR_OK && m && m->data[0] == 0, RL "the Sercomm FG1000R, the same Create: answered 0, "
				       "attribute 1 stays 0 (RW in Sercomm's table: its Create does not carry it)");
		}
	}
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_request_create_dropped);

/* C1b — an attribute the OEM's class LACKS is in none of its Creates. CIG's GemTraffDesc (280) has attributes 1 / 2 alone (its
 * table document: CIR, PIR — RWS), so the stock ONT's Create carries 8 bytes; omcid's class carries 1-8 (20 bytes). The content
 * below holds a value in every attribute of omcid's layout (CBS 3000, PBS 4000, colour mode 1, the markings 2 / 3, meter type 2):
 * under the G-010G-R only CIR / PIR are stored and reach the traffic descriptor record, with no device all eight */
static void t_request_create_lacked(void)
{
	static struct mib mib;
	static struct cap cap;
	struct omci_ctx ctx;
	u8 rsp[OMCI_FRAME_MAX], c[20];
	struct omci_msg r;
	set_be32(c, 1000000); set_be32(c + 4, 2000000); set_be32(c + 8, 3000); set_be32(c + 12, 4000);
	c[16] = 1; c[17] = 2; c[18] = 3; c[19] = 2;
	for (int dev = 0; dev < 2; dev++) {
		static const u8 zero[12];
		struct omci_qos_td td;
		const struct me *m;
		u32 idx = 0xffff;
		u8 res;
		bool rec;
		omcid_test_persona_set(dev ? omcid_persona_find("g010g_r") : NULL);
		mib_init(&mib);
		cap_ctx(&ctx, &mib, &cap);
		cap.fake = true;
		memset(&r, 0, sizeof r);
		memset(&td, 0, sizeof td);
		res = xfer(&ctx, &mib, (u16)(0x90 + dev), OMCI_ACT_CREATE, 280, 1, c, sizeof c, rsp, &r) == 0 && r.content_len ?
		      r.content[0] : 0xff;
		m = mib_me_find(&mib, 280, 1);
		rec = omci_map_index_get(&ctx, OMCI_MAP_TRAFFDESCR, 1, &idx) == OMCI_API_SUCCESS &&
		      omci_api_traffic_descriptor_get(&ctx, idx, &td) == 0 && td.valid == 1;
		if (dev)
			expect(res == OMCI_MR_OK && m && !memcmp(m->data, c, 8) && !memcmp(m->data + 8, zero, 12) && rec &&
			       td.cir == 1000000 && td.pir == 2000000 && !td.cbs && !td.pbs && !td.color_mode && !td.meter_type,
			       RL "the G-010G-R, a 280 Create of omcid's 20 bytes: answered 0, CIR / PIR stored and in the traffic "
			       "descriptor record, 3-8 (attributes CIG's class lacks) not carried: 0");
		else
			expect(res == OMCI_MR_OK && m && !memcmp(m->data, c, 20) && rec && td.cbs == 3000 && td.pbs == 4000 &&
			       td.color_mode == 1 && td.meter_type == 2,
			       RL "no device, the same 280 Create: all eight attributes stored and in the record (omcid's layout)");
		if (res != OMCI_MR_OK || !m || !rec)
			SAY("  " RL "280 Create (%s): result %u, ME %s, record %s\n", dev ? "g010g_r" : "no device", res, m ? "made" : "none",
			    rec ? "valid" : "none");
	}
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_request_create_lacked);

/*@ ============================================================================================================================
 * C2 — THE REQUEST A CLASS DOES NOT TAKE (W1334 §5.8 part C2). The requests are OLT frames to the daemon environment's MIB
 * (omcid_test_cli_env*, origin OLT): the dispatcher's whole path, the answer rule included */
#define RA "request action: "
static u16 g_ra_tci = 0x5200;
static struct omci_msg g_ra_r;
static u8 g_ra_rsp[OMCI_FRAME_MAX];

/* one OLT request (a mask first for every action but Create): its result, 0xff = no answer */
static u8 ra_req(u8 act, u16 cls, u16 inst, u16 mask, const u8 *v, u32 nv)
{
	u8 c[OMCI_BASELINE_CONTENT];
	u32 n = 0;
	memset(c, 0, sizeof c);
	if (act != OMCI_ACT_CREATE) {
		set_be16(c, mask);
		n = 2;
	}
	if (nv && n + nv <= sizeof c) {
		memcpy(c + n, v, nv);
		n += nv;
	}
	memset(&g_ra_r, 0, sizeof g_ra_r);
	return xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), g_ra_tci++, act, cls, inst, c, n, g_ra_rsp, &g_ra_r) == 0 &&
	       g_ra_r.content_len ? g_ra_r.content[0] : 0xff;
}

/* the daemon environment under p (NULL = no device): its own MIB text where `own`, else the module's template; OLT frames */
static bool ra_env(const struct omcid_persona *p, bool own)
{
	omcid_test_persona_set(p);
	if (!(own ? p && p->mib && omcid_test_cli_env_text(p->mib, p->mib_len, 160u)
		  : omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini"))) {
		omcid_test_persona_set(NULL);
		return false;
	}
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	return true;
}

static void ra_end(void)
{
	omcid_test_cli_env_end();
	omcid_test_persona_set(NULL);
}

/* does class cls's entry in force carry a word without action a */
static bool ra_lacks(u16 cls, u8 a)
{
	const struct omcid_lib_class *lc = omcid_persona_class_fact(cls);
	return lc && lc->act_word && !(lc->actions & (1u << (a - 1u)));
}

/* loop detection's Create content, valid in omcid's layout (attributes 1-5: 'aaaa', 2, 1, 1, 1) */
static const u8 C65528[12] = { 'a', 'a', 'a', 'a', 0, 2, 0, 1, 0, 1, 0, 1 };

static void t_request_action_create(void)
{
	static u8 before[OMCID_ME_DATA_MAX];
	struct mib *mb;
	const struct me_class *k;
	struct me *m0;
	u8 c45[32], z[4] = { 0 }, ds, r1, r2, r3, r4, r5;
	bool had46, same0;
	if (!ra_env(omcid_persona_find("g010g_r"), true)) {
		expect(0, RA "the G-010G-R's MIB builds from its own template");
		return;
	}
	mb = omcid_test_cli_mib();
	k = mib_class_lookup(mb, 65528);
	m0 = mib_me_find(mb, 65528, 0);
	expect(omcid_persona_slot(OMCID_POL_ABSENT_ACTION) == OMCID_AA_2 && ra_lacks(65528, OMCI_ACT_CREATE) && k &&
	       k->actions[OMCI_ACT_CREATE] && m0,
	       RA "the G-010G-R states the slot (2); its template holds 65528 #0; CIG's 65528 entry carries its table's word without "
	       "the Create bit, while omcid's class has a Create handler");
	if (m0)
		memcpy(before, m0->data, sizeof before);
	r1 = ra_req(OMCI_ACT_CREATE, 65528, 0, 0, C65528, sizeof C65528);
	same0 = m0 && mib_me_find(mb, 65528, 0) == m0 && !memcmp(m0->data, before, sizeof before);
	expect(r1 == OMCI_MR_NOT_SUPPORTED && same0,
	       RA "the G-010G-R, Create 65528 #0 (an instance it holds; no Create bit): answered 2, not 7 — the ME unchanged");
	ds = mib_data_sync_get(mb);
	r2 = ra_req(OMCI_ACT_CREATE, 12, 0x0f01, 0, NULL, 0);
	expect(ra_lacks(12, OMCI_ACT_CREATE) && r2 == OMCI_MR_NOT_SUPPORTED && !mib_me_find(mb, 12, 0x0f01) &&
	       omcid_accept_kind(12, 0x0f01, NULL) == 0 && mib_data_sync_get(mb) == ds,
	       RA "Create 12 #0x0f01 (CIG's CesUni, no Create bit) -> 2: no ME, nothing stored, the data sync unmoved");
	r3 = ra_req(OMCI_ACT_SET, 12, 0x0f01, 0x8000, z, 1);
	expect(r3 == OMCI_MR_UNKNOWN_ME_INST,
	       RA "its Set then -> 5, an instance the module lacks (MecMgr: 2 then 5; the default policy's store kept it before: 0)");
	msbp_content(c45, 1, 1, 0, 0, 0);
	r4 = ra_req(OMCI_ACT_CREATE, 45, 0x0f01, 0, c45, 17);
	had46 = mib_me_find(mb, 46, 0x0f01) != NULL;
	r5 = ra_req(OMCI_ACT_CREATE, 46, 0x0f01, 0, NULL, 0);
	expect(r4 == OMCI_MR_OK && mib_me_find(mb, 45, 0x0f01) && had46 && ra_lacks(46, OMCI_ACT_CREATE) &&
	       r5 == OMCI_MR_NOT_SUPPORTED,
	       RA "Create 45 #0x0f01 (the bit) -> 0, as today; a Create of its companion 46 #0x0f01, which the module holds (no bit) "
	       "-> 2, not 7 (MecMgr's own answer to the 46 it holds: its action check comes first)");
	if (r1 != 2 || !same0 || r2 != 2 || r3 != 5 || r4 != 0 || r5 != 2 || !had46)
		SAY("  " RA "create: 65528 #0 %u (unchanged %d), 12 %u then Set %u, 45 %u, 46 (held %d) %u\n", r1, same0, r2, r3, r4,
		    had46, r5);
	ra_end();
}
OMCID_UTEST(t_request_action_create);

static void t_request_action_set(void)
{
	static u8 before[OMCID_ME_DATA_MAX];
	struct mib *mb;
	const struct me *m;
	u8 c[4] = { 0 }, v2[2] = { 0x12, 0x34 }, one = 1, r1, r2, r3, r6;
	if (!ra_env(omcid_persona_find("g010g_r"), true)) {
		expect(0, RA "the G-010G-R's MIB builds from its own template");
		return;
	}
	mb = omcid_test_cli_mib();
	r1 = ra_req(OMCI_ACT_CREATE, 65284, 0x0f01, 0, c, 3);
	m = mib_me_find(mb, 65284, 0x0f01);
	if (m)
		memcpy(before, m->data, sizeof before);
	r2 = ra_req(OMCI_ACT_SET, 65284, 0x0f01, 0x4000, v2, 2);
	expect(r1 == OMCI_MR_OK && m && !ra_lacks(65284, OMCI_ACT_CREATE) && ra_lacks(65284, OMCI_ACT_SET) &&
	       r2 == OMCI_MR_NOT_SUPPORTED && !memcmp(m->data, before, sizeof before),
	       RA "Create 65284 #0x0f01 (CIG's AluVoipCallStatistics: the Create bit) -> 0; a Set of it (no Set bit) -> 2, the ME "
	       "unchanged (MecMgr's 2; the module answered 1)");
	r3 = ra_req(OMCI_ACT_SET, 65284, 0x0f02, 0x4000, v2, 2);
	expect(r3 == OMCI_MR_UNKNOWN_ME_INST,
	       RA "a Set of 65284 #0x0f02, an instance the module lacks -> 5: the instance is looked up first (MecMgr: 5 whatever "
	       "the bit)");
	r6 = ra_req(OMCI_ACT_SET, 256, 0, 0x1000, &one, 1);
	expect(!ra_lacks(256, OMCI_ACT_SET) && r6 == OMCI_MR_OK,
	       RA "a Set of a class with the Set bit (ONU-G #0 attribute 4, writable in CIG's table) -> 0, as today");
	if (r1 || r2 != 2 || r3 != 5 || r6)
		SAY("  " RA "set: 65284 create %u set %u absent %u; 256 %u\n", r1, r2, r3, r6);
	ra_end();
}
OMCID_UTEST(t_request_action_set);

static void t_request_action_off(void)
{
	u8 r1, r2, r3, r4;
	int kind;
	bool pre;
	/* the slot default, a word in force: the G-010G-D (Nokia's table takes no Create of 65528 either) */
	if (!ra_env(omcid_persona_find("g010g_d"), false)) {
		expect(0, RA "the G-010G-D's daemon MIB builds");
		return;
	}
	pre = omcid_persona_slot(OMCID_POL_ABSENT_ACTION) == OMCID_AA_DEFAULT && ra_lacks(65528, OMCI_ACT_CREATE);
	r1 = ra_req(OMCI_ACT_CREATE, 65528, 0, 0, C65528, sizeof C65528);
	kind = omcid_accept_kind(65528, 0, NULL);
	ra_end();
	expect(pre && r1 == OMCI_MR_OK && kind == 1,
	       RA "the G-010G-D (its table: no Create bit of 65528 either; the slot default): Create 65528 #0 as today — the class "
	       "refuses the zeros its layout leaves (W1334_parts/C1b.md §3), the default policy's store keeps it, 0 — never 2");
	/* no device */
	if (!ra_env(NULL, false)) {
		expect(0, RA "the module's own MIB builds");
		return;
	}
	r2 = ra_req(OMCI_ACT_CREATE, 65528, 0, 0, C65528, sizeof C65528);
	r3 = ra_req(OMCI_ACT_CREATE, 12, 0x0f01, 0, NULL, 0);
	ra_end();
	expect(r2 == OMCI_MR_OK && r3 == OMCI_MR_OK,
	       RA "no device: Create 65528 #0 -> 0 and Create 12 #0x0f01 -> 0 (the default policy keeps it), as today");
	/* the G-010G-R with its class facts set aside by the owner: the slot stays, no word is in force */
	omcid_test_rows_set(OMNG_PROW_SWITCH, "-model.classes");
	if (!ra_env(omcid_persona_find("g010g_r"), true)) {
		omcid_test_rows_set(OMNG_PROW_SWITCH, NULL);
		expect(0, RA "the G-010G-R's MIB builds with its class facts set aside");
		return;
	}
	pre = omcid_persona_slot(OMCID_POL_ABSENT_ACTION) == OMCID_AA_2 && !omcid_persona_class_fact(12);
	r4 = ra_req(OMCI_ACT_CREATE, 12, 0x0f01, 0, NULL, 0);
	ra_end();
	omcid_test_rows_set(OMNG_PROW_SWITCH, NULL);
	expect(pre && r4 == OMCI_MR_OK,
	       RA "the G-010G-R with its class facts set aside (-device.classes): the slot in force, no word — Create 12 #0x0f01 is "
	       "not judged (the default policy keeps it, 0)");
	if (r1 || kind != 1 || r2 || r3 || r4)
		SAY("  " RA "off: g010g_d %u (kind %d), no device %u / %u, set aside %u\n", r1, kind, r2, r3, r4);
}
OMCID_UTEST(t_request_action_off);

/* a synthetic library and its one OEM table document, read by THE loader through this reader ('…' JSON) */
#define RA_DIR "C2LIB/"
#define RA_SHA "c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2c2"
#define RA_SHA2 "c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3"   /* (another binary: the loader keeps a table it read) */
#define RA_SHA3 "c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4c4"   /* (C4: the table whose 65030 word was not read) */
#define RU_SHA "c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5c5"   /* (C5: the synthetic table its policies name) */
static const char *g_ra_libt, *g_ra_tab;
static long ra_read(void *user, const char *path, char *buf, u32 cap)
{
	const char *t = NULL;
	size_t n;
	if (strncmp(path, RA_DIR, sizeof RA_DIR - 1))
		return omcid_test_lib_read(user, path, buf, cap);
	if (str_eq(path + sizeof RA_DIR - 1, "personas.json"))
		t = g_ra_libt;
	else if (str_eq(path + sizeof RA_DIR - 1, "oem_tables/" RA_SHA ".json") ||
		 str_eq(path + sizeof RA_DIR - 1, "oem_tables/" RA_SHA2 ".json") ||
		 str_eq(path + sizeof RA_DIR - 1, "oem_tables/" RA_SHA3 ".json") ||
		 str_eq(path + sizeof RA_DIR - 1, "oem_tables/" RU_SHA ".json"))
		t = g_ra_tab;
	if (!t)
		return -ENOENT;
	if ((n = strlen(t)) >= cap)
		return -EFBIG;
	memcpy(buf, t, n + 1);
	for (char *q = buf; *q; q++)
		if (*q == '\'')
			*q = '"';
	return omcid_test_fmt4(buf, cap);
}
static const struct omcid_library *ra_load(const char *lib, const char *tab)
{
	omcid_test_lib_sweep();
	g_ra_libt = lib;
	g_ra_tab = tab;
	return omcid_library_refresh(RA_DIR "personas.json", omcid_test_lib_tmpl(), NULL, ra_read, NULL, NULL);
}

static const struct omcid_persona *ra_in(const struct omcid_library *l, const char *name)
{
	for (u32 i = 0; l && i < l->n; i++)
		if (str_eq(l->p[i].name, name))
			return &l->p[i];
	return NULL;
}

/* the model c2t (a template device — the G-010G-R's MIB text, which loads under any model —: its classes of its own register)
 * states the slot and names table t1; its hand class 65033 beside the table. The table: 65030 (Create + Get, no Create handler:
 * the default policy keeps a Create), 65031 (Create + Set + Get), 65032 (Get alone) */
#define RA_LIBP(sha, pol, cls) "{'format': 4, 'oem_tables': [{'id': 't1', 'sha256': '" sha "', 'label': 'T'}], 'devices': " \
	"[{'name': 'c2t', 'label': 'C2 table', 'evidence': 'model', 'mib': 'g010g_r.ini', " pol "'oem_tables': " \
	"{'id': 't1', 'sha256': '" sha "'}" cls "}], 'families': [{'name': 's1', 'label': 'S one', 'maker': 'M', 'software': " \
	"'st', 'maker_codes': ['AAAA']}]}"
#define RA_POL2 "'policy': {'absent_action': '2'}, "
#define RA_LIB(sha, cls) RA_LIBP(sha, RA_POL2, cls)
#define RA_HAND ", 'classes': [{'class': 65033, 'attrs': [{'n': 1, 'size': 1, 'access': 'RWS'}], 'creatable': true}]"
#define RA_TAB(sha, w30) "{'id': 't1', 'sha256': '" sha "', 'known_classes': {'v': [65030, 65031, 65032]}, 'classes': [" \
	"{'class': 65030, 'name': 'A'" w30 ", 'attrs': [{'n': 1, 'size': 1, 'access': 'RW'}]}, " \
	"{'class': 65031, 'name': 'B', 'actions': 392, 'creatable': true, 'attrs': [{'n': 1, 'size': 1, 'access': 'RWS'}]}, " \
	"{'class': 65032, 'name': 'C', 'actions': 256, 'creatable': true, 'attrs': [{'n': 1, 'size': 1, 'access': 'RWS'}]}]}"

static void t_request_action_table(void)
{
	const struct omcid_library *l;
	const struct omcid_persona *d, *a = NULL;
	char why[192] = "";
	u8 one = 1, r[8];
	int k30 = -1;
	bool pre = false, bad = false;
	memset(r, 0xff, sizeof r);
	l = ra_load(RA_LIB(RA_SHA, RA_HAND), RA_TAB(RA_SHA, ", 'actions': 264"));
	d = ra_in(l, "c2t");
	if (d)
		a = omcid_library_attach(d, why, sizeof why);
	if (a && ra_env(a, true)) {
		struct mib *mb = omcid_test_cli_mib();
		const struct omcid_lib_class *h = omcid_persona_class_fact(65033);
		pre = omcid_persona_slot(OMCID_POL_ABSENT_ACTION) == OMCID_AA_2 && !ra_lacks(65030, OMCI_ACT_CREATE) &&
		      ra_lacks(65030, OMCI_ACT_SET) && ra_lacks(65032, OMCI_ACT_CREATE) && h && !h->act_word &&
		      mib_class_lookup(mb, 65031) && !mib_class_lookup(mb, 65030)->actions[OMCI_ACT_CREATE];
		r[0] = ra_req(OMCI_ACT_CREATE, 65031, 1, 0, &one, 1);
		r[1] = ra_req(OMCI_ACT_SET, 65031, 1, 0x8000, &one, 1);
		r[2] = ra_req(OMCI_ACT_CREATE, 65032, 1, 0, &one, 1);
		r[6] = (u8)(!mib_me_find(mb, 65032, 1) && omcid_accept_kind(65032, 1, NULL) == 0);
		r[3] = ra_req(OMCI_ACT_CREATE, 65030, 1, 0, NULL, 0);
		k30 = omcid_accept_kind(65030, 1, NULL);
		r[4] = ra_req(OMCI_ACT_SET, 65030, 1, 0x8000, &one, 1);
		r[5] = ra_req(OMCI_ACT_SET, 65030, 2, 0x8000, &one, 1);
		r[7] = ra_req(OMCI_ACT_CREATE, 65033, 1, 0, &one, 1);
		ra_end();
	} else {
		SAY("  " RA "table: %s\n", l && !l->loaded ? l->error : why);
	}
	expect(pre, RA "the synthetic table: the model states the slot; 65030's word has Create and lacks Set, 65032's lacks Create; "
	       "the hand class 65033 has no word");
	expect(r[0] == OMCI_MR_OK && r[1] == OMCI_MR_OK, RA "a Create and a Set of a class whose word takes them (65031) -> 0");
	expect(r[2] == OMCI_MR_NOT_SUPPORTED && r[6] == 1, RA "a Create of a class whose word lacks Create (65032) -> 2, no ME, "
	       "nothing stored");
	expect(r[3] == OMCI_MR_OK && k30 == 1 && r[4] == OMCI_MR_NOT_SUPPORTED,
	       RA "65030 (the Create bit, no Create handler): its Create kept by the default policy's store; a Set of it (no Set bit) "
	       "-> 2 — an instance the store answers as present is found");
	expect(r[5] != OMCI_MR_NOT_SUPPORTED && r[5] != 0xff,
	       RA "a Set of 65030 #2, which nobody holds: not 2 — the instance is looked up first");
	expect(r[7] == OMCI_MR_OK, RA "the hand class 65033 beside the table (no word): never judged — its Create -> 0");
	if (!pre || r[0] || r[1] || r[2] != 2 || r[6] != 1 || r[3] || k30 != 1 || r[4] != 2 || r[5] == 2 || r[7])
		SAY("  " RA "table: %u %u | %u (clean %u) | %u (kind %d) %u %u | %u\n", r[0], r[1], r[2], r[6], r[3], k30, r[4], r[5],
		    r[7]);
	/*@ THE loader: the member on every table entry (W1334 C4: absent refused — null is "not read", below), on no hand entry */
	l = ra_load(RA_LIB(RA_SHA2, ""), RA_TAB(RA_SHA2, ""));
	d = ra_in(l, "c2t");
	why[0] = 0;
	a = d ? omcid_library_attach(d, why, sizeof why) : NULL;
	bad = bad || a || !strstr(why, "no actions member");
	if (a || !strstr(why, "no actions member"))
		SAY("  " RA "table: a table entry without the member: %s\n", a ? "attached" : why);
	l = ra_load(RA_LIB(RA_SHA, ", 'classes': [{'class': 65033, 'attrs': [{'n': 1, 'size': 1, 'access': 'RWS'}], 'creatable': true, "
			   "'actions': 8}]"), RA_TAB(RA_SHA, ", 'actions': 264"));
	bad = bad || !l || l->loaded || !strstr(l->error, "actions is an OEM table document's word");
	if (l && (l->loaded || !strstr(l->error, "actions is an OEM table document's word")))
		SAY("  " RA "table: a hand entry naming actions: %s\n", l->loaded ? "loaded" : l->error);
	expect(!bad, RA "THE loader refuses a table entry without its actions member, and a hand entry (a model's) naming one");
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_request_action_table);

/*@ W1334 C4 (W1416): the table above with 65030's word NOT READ (`actions` null) under the model c2t, with the slot 2 (pol) or no
 * slot at all: r[0] Create 65030 #1, r[1] Set 65030 #1, r[2] Create 65032 #1 (its word lacks Create); *nul = 65030's entry is in
 * force with no word and 65032's lacks Create. false = the library did not attach (said) */
static bool ra_null_run(const char *lib, u8 r[3], bool *nul)
{
	const struct omcid_library *l = ra_load(lib, RA_TAB(RA_SHA3, ", 'actions': null"));
	const struct omcid_persona *d = ra_in(l, "c2t"), *a = NULL;
	char why[192] = "";
	u8 one = 1;
	memset(r, 0xff, 3);
	*nul = false;
	if (d)
		a = omcid_library_attach(d, why, sizeof why);
	if (!a || !ra_env(a, true)) {
		SAY("  " RA "null: %s\n", l && !l->loaded ? l->error : why);
		return false;
	}
	{
		const struct omcid_lib_class *lc = omcid_persona_class_fact(65030);
		*nul = lc && !lc->act_word && ra_lacks(65032, OMCI_ACT_CREATE);
	}
	r[0] = ra_req(OMCI_ACT_CREATE, 65030, 1, 0, NULL, 0);
	r[1] = ra_req(OMCI_ACT_SET, 65030, 1, 0x8000, &one, 1);
	r[2] = ra_req(OMCI_ACT_CREATE, 65032, 1, 0, &one, 1);
	ra_end();
	return true;
}

static void t_request_action_null(void)
{
	u8 r2[3], r0[3];
	bool n2 = false, n0 = false, ok2, ok0;
	ok2 = ra_null_run(RA_LIBP(RA_SHA3, RA_POL2, ""), r2, &n2);
	ok0 = ra_null_run(RA_LIBP(RA_SHA3, "", ""), r0, &n0);
	omcid_test_lib_sweep();
	expect(ok2 && ok0 && n2 && n0, RA "null: a table whose 65030 word was not read (null) loads — the class KEPT, its entry in "
	       "force with NO word —, under the slot 2 and with no slot");
	/* (the no-slot answers are not 2, so a word of 0 read for the null — 2 to every Create and Set — cannot match them) */
	expect(ok2 && ok0 && r0[0] == OMCI_MR_OK && r0[1] == OMCI_MR_OK && r2[0] == r0[0] && r2[1] == r0[1],
	       RA "null: under the slot 2 a Create and a Set of the class whose word was not read are answered as with no slot at "
	       "all (0: the default policy keeps them) — never 2");
	expect(ok2 && ok0 && r2[2] == OMCI_MR_NOT_SUPPORTED && r0[2] != OMCI_MR_NOT_SUPPORTED,
	       RA "null: beside it, the Create of a class whose word lacks Create -> 2 under the slot, as before (not 2 without it)");
	if (r2[0] || r2[1] || r0[0] || r0[1] || r2[2] != 2 || r0[2] == 2)
		SAY("  " RA "null: slot 2 %u %u %u | no slot %u %u %u\n", r2[0], r2[1], r2[2], r0[0], r0[1], r0[2]);
}
OMCID_UTEST(t_request_action_null);

/* the access word WS: a template device's class of its own (1 RWS, 2 WS, 3 W) and a restatement of omcid's ME 11 (1 WS) */
static const char WS_LIB[] = "{'format': 4, 'devices': [{'name': 'ws1', 'label': 'WS test', 'evidence': 'model', 'mib': "
			     "'g010g_r.ini', 'classes': [{'class': 11, 'attrs': [{'n': 1, 'size': 1, 'access': 'WS'}, {'n': 3, "
			     "'size': 1, 'access': 'RWS'}]}, {'class': 65020, 'attrs': [{'n': 1, 'size': 1, 'access': 'RWS'}, "
			     "{'n': 2, 'size': 2, 'access': 'WS'}, {'n': 3, 'size': 2, 'access': 'W'}], 'creatable': true}]}], "
			     "'families': [{'name': 's1', 'label': 'S one', 'maker': 'M', 'software': 'st', 'maker_codes': "
			     "['AAAA']}]}";

struct ra_kv { const char *k, *v; };
static const struct ra_kv *g_ra_uci;
static long ra_uci(void *user, const char *path, char *out, u32 cap)
{
	(void)user;
	for (const struct ra_kv *q = g_ra_uci; q && q->k; q++)
		if (str_eq(q->k, path))
			return (long)strlcpy(out, q->v, cap);
	return -1;
}
static int ra_envget(void *user, const char *name, char *out, u32 cap)
{
	(void)user; (void)name; (void)out; (void)cap;
	return -16;
}
static bool ra_file(void *user, const char *path)
{
	(void)user;
	return !strncmp(path, "/etc/mibs/", 10);
}

static void t_request_access_ws(void)
{
	static struct omcid_cfg cfg;
	static char exp[65536], wrap[65536 + 64];
	static const struct ra_kv UCI[] = { { "gpon.onu.persona", "ws1" }, { NULL, NULL } };
	const struct omcid_cfg_io io = { NULL, ra_uci, ra_envget, ra_file, NULL, 0 };
	const struct omcid_library *l = ra_load(WS_LIB, NULL);
	const struct omcid_persona *d = ra_in(l, "ws1");
	struct omcid_lib_local res;
	struct omcid_attr_shown a1;
	struct mib *mb;
	const struct me *m;
	u8 c[3] = { 0x11, 0x22, 0x22 }, v[2] = { 0x33, 0x33 }, r1 = 0xff, r2 = 0xff, rg2 = 0xff, rg3 = 0xff, rg1 = 0xff;
	u16 m2 = 0xffff, m3 = 0xffff;
	bool stored = false, set = false, ok;
	char why[200] = "";
	strbuf sb;
	if (!d || !ra_env(d, true)) {
		expect(0, RA "WS: the synthetic model ws1 loads (the loader takes the word) and its MIB builds");
		if (l && !l->loaded)
			SAY("  " RA "WS: %s\n", l->error);
		omcid_test_lib_sweep();
		return;
	}
	mb = omcid_test_cli_mib();
	omcid_attr_shown(NULL, omcid_class_resolve(11), 1, &a1);
	expect(!a1.readable && a1.writable && a1.set_by_create,
	       RA "WS: a restatement's word through the accessor (ME 11 attribute 1) — not readable, writable, set by create");
	r1 = ra_req(OMCI_ACT_CREATE, 65020, 1, 0, c, sizeof c);
	m = mib_me_find(mb, 65020, 1);
	stored = m && m->data[0] == 0x11 && get_be16(m->data + 1) == 0x2222;
	r2 = ra_req(OMCI_ACT_SET, 65020, 1, 0x4000, v, 2);
	m = mib_me_find(mb, 65020, 1);
	set = m && get_be16(m->data + 1) == 0x3333;
	rg2 = ra_req(OMCI_ACT_GET, 65020, 1, 0x4000, NULL, 0);
	m2 = g_ra_r.content_len >= 3 ? get_be16(g_ra_r.content + 1) : 0xffff;
	rg3 = ra_req(OMCI_ACT_GET, 65020, 1, 0x2000, NULL, 0);
	m3 = g_ra_r.content_len >= 3 ? get_be16(g_ra_r.content + 1) : 0xffff;
	rg1 = ra_req(OMCI_ACT_GET, 65020, 1, 0x8000, NULL, 0);
	ra_end();
	expect(r1 == OMCI_MR_OK && stored, RA "WS: a Create of the class of its own carries the WS attribute (2 = 0x2222 stored)");
	expect(r2 == OMCI_MR_OK && set, RA "WS: a Set of it is taken (2 = 0x3333)");
	expect(rg1 == OMCI_MR_OK && rg2 == rg3 && m2 == m3 && !(m2 & 0x4000),
	       RA "WS: a Get of it is answered as a W attribute's Get is (not readable: the same result, the attribute not "
	       "returned); the RWS one is read");
	if (r1 || !stored || r2 || !set || rg1 || rg2 != rg3 || m2 != m3 || (m2 & 0x4000))
		SAY("  " RA "WS: create %u stored %d, set %u set %d, get 2 -> %u (%#06x), get 3 -> %u (%#06x), get 1 -> %u\n", r1,
		    stored, r2, set, rg2, m2, rg3, m3, rg1);
	/* the export renders WS, and THE loader takes the export again */
	g_ra_uci = UCI;
	omcid_cfg_resolve(&cfg, 0, &io);
	sb_init(&sb, exp, sizeof exp);
	ok = omcid_profile_export(&cfg, &sb, why, sizeof why) == 0 && !sb.overflow;
	expect(ok && strstr(exp, "{\"n\":2,\"size\":2,\"access\":\"WS\"}") && strstr(exp, "{\"n\":1,\"size\":1,\"access\":\"WS\"}"),
	       RA "WS: the export renders the word — the class of its own's attribute 2 and the restatement's attribute 1");
	snprintf(wrap, sizeof wrap, "{\"format\": 4, \"kind\": \"export\", %s", exp + 1);
	memset(&res, 0, sizeof res);
	expect(ok && omcid_library_check_profile(omcid_library_current(), NULL, wrap, (u32)strlen(wrap), &res),
	       RA "WS: THE loader takes the export again");
	if (!ok || res.error[0] || !strstr(exp, "\"access\":\"WS\""))
		SAY("  " RA "WS export: %s %s\n  %.600s\n", why, res.error, exp);
	g_ra_uci = NULL;
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_request_access_ws);

/* THE DAEMON'S PATH: the profile omcid_cfg_resolve gives these UCI options (every other unset: "" — omcid's own reading, never
 * the tests' NULL rows of omcid_test_persona_set), copied into *out */
static void ra_resolved(const struct ra_kv *uci, struct omcid_profile *out)
{
	static struct omcid_cfg cfg;
	const struct omcid_cfg_io io = { NULL, ra_uci, ra_envget, ra_file, NULL, 0 };
	g_ra_uci = uci;
	omcid_cfg_resolve(&cfg, 0, &io);
	g_ra_uci = NULL;
	*out = cfg.prof;
}

static void t_request_action_resolve(void)
{
#define RA_ID { "gpon.onu.vendor_id", "ALCL" }, { "gpon.onu.equipment_id", "G-010G-R" }
	static const struct ra_kv BY_ID[] = { RA_ID, { NULL, NULL } };
	static const struct ra_kv BY_NAME[] = { RA_ID, { "gpon.onu.persona", "g010g_r" }, { NULL, NULL } };
	static const struct ra_kv ID_ROW[] = { RA_ID, { "gpon.onu.persona", "u_ra" }, { "gpon.u_ra", "profile" },
					       { "gpon.u_ra.policy", "cp_type_any=on" }, { NULL, NULL } };
	static const struct ra_kv NAME_ROW[] = { RA_ID, { "gpon.onu.persona", "u_ra" }, { "gpon.u_ra", "profile" },
						 { "gpon.u_ra.base", "g010g_r" }, { "gpon.u_ra.policy", "cp_type_any=on" }, { NULL, NULL } };
	static const struct ra_kv ID_OFF[] = { RA_ID, { "gpon.onu.persona", "u_ra" }, { "gpon.u_ra", "profile" },
					       { "gpon.u_ra.policy", "unknown_class=default" }, { NULL, NULL } };
#undef RA_ID
	static const struct { const struct ra_kv *uci; const char *what; u8 uc; bool cp; } C[] = {
		{ BY_ID, "by its identity, no owner rows", OMCID_UC_4, false },
		{ BY_NAME, "by name, no owner rows", OMCID_UC_4, false },
		{ ID_ROW, "by its identity, the custom profile's item cp_type_any=on", OMCID_UC_4, true },
		{ NAME_ROW, "by name in the custom profile, its item cp_type_any=on", OMCID_UC_4, true },
		{ ID_OFF, "by its identity, the custom profile's item unknown_class=default", OMCID_UC_DEFAULT, false },
	};
	static struct omcid_profile p, row;
	u8 r = 0xff;
	omcid_test_lib_sweep();
	for (u32 i = 0; i < ARRAY_LEN(C); i++) {
		bool base, aa, uc, cp;
		char name[200];
		ra_resolved(C[i].uci, &p);
		base = p.base && str_eq(p.base->name, "g010g_r");
		aa = p.policy.slot[OMCID_POL_ABSENT_ACTION] == OMCID_AA_2;
		uc = p.policy.slot[OMCID_POL_UNKNOWN_CLASS] == C[i].uc;
		cp = ((p.policy.behaviours & OMCID_PQ_CP_TYPE_ANY) != 0) == C[i].cp;
		snprintf(name, sizeof name, RA "resolve: the G-010G-R %s: absent_action 2 kept (no item names it), "
			 "unknown_class %s, cp_type_any %s", C[i].what, C[i].uc ? "4" : "default (the owner's item)",
			 C[i].cp ? "on (the owner's item)" : "off");
		expect(base && aa && uc && cp, name);
		if (!base || !aa || !uc || !cp)
			SAY("  " RA "resolve %s: base %s, absent_action %u, unknown_class %u, behaviours %#x\n", C[i].what,
			    p.base ? p.base->name : "-", p.policy.slot[OMCID_POL_ABSENT_ACTION], p.policy.slot[OMCID_POL_UNKNOWN_CLASS],
			    p.policy.behaviours);
		if (C[i].uci == ID_ROW)
			row = p;
	}
	/* the profile so resolved, in force under the G-010G-R's own MIB: Create 12 #0x0f01 (CIG's CesUni, no Create bit) -> 2 */
	if (!ra_env(omcid_persona_find("g010g_r"), true)) {
		expect(0, RA "resolve: the G-010G-R's MIB builds from its own template");
		return;
	}
	omcid_profile_set(&row);
	r = ra_req(OMCI_ACT_CREATE, 12, 0x0f01, 0, NULL, 0);
	ra_end();
	expect(r == OMCI_MR_NOT_SUPPORTED, RA "resolve: the daemon's profile with an owner row in force answers Create 12 #0x0f01 "
	       "(no Create bit) 2");
	if (r != OMCI_MR_NOT_SUPPORTED)
		SAY("  " RA "resolve: Create 12 #0x0f01 under the resolved profile -> %u\n", r);
}
OMCID_UTEST(t_request_action_resolve);

/* ================================================================================================================================
 * C5 — A CLASS THE STOCK ONT LACKS (omcid_dispatch.c, omcid_persona_unknown; the policy slots unknown_class {default, 4, 0} and
 * create_unknown_class {unknown_class, default, 4, 0}). Every check is named "request unknown". The model c2t (the G-010G-R's MIB
 * text, which loads under any model) names the synthetic table t1, so its class set is 65030-65032 and the module's FEC PM 312
 * (the household ONT's case: its firmware lacks the class, omcid models it) is OUTSIDE it; 312 #0x8001 sits on the text's ANI-G
 * #0x8001. A Get / a Create / a Get / a Set / a Delete of it, under each word, and a Create then a Get under each pair of words */
#define RU "request unknown: "
#define RU_CLS 312u
#define RU_INST 0x8001u
#define RU_MASK 0xbe00u   /* (the household OLT's Get of FEC PM: attributes 1, 3-7) */

/* the request's answer carries nothing past its result: every content byte after the first is 0 */
static bool ru_bare(void)
{
	for (u32 i = 1; i < g_ra_r.content_len; i++)
		if (g_ra_r.content[i])
			return false;
	return g_ra_r.content_len > 0;
}

/* is (cls, inst) in the MIB upload */
static bool ru_uploaded(struct mib *m, u16 cls, u16 inst)
{
	(void)mib_copy_ex(omcid_test_cli_ctx(), m);
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		if (e && e->class_id == cls && e->instance == inst)
			return true;
	}
	return false;
}

static const struct omcid_asked_row *ru_ledger(u16 cls, u8 action)
{
	const struct omcid_asked_row *r;
	for (u32 i = 0; (r = omcid_asked_row_at(i)) != NULL; i++)
		if (r->cls == cls && r->action == action)
			return r;
	return NULL;
}

/* what one policy answers (r: Get, Create, Get, Set, Delete of 312 #0x8001; bare: each answer carried nothing past its result) */
struct ru_out {
	bool ok, outside, in_set, denied, up263, made, kept, gone, ctl_kept;
	u8 r[5], ledger;
	bool bare[5];
	int sync;
};

/* the synthetic library with POL (the policy member and any other member of the model, as JSON text) in force, the daemon's MIB
 * on its text: the five requests, or (full false) the Create and the Get after it alone (r[1], r[2]) */
static bool ru_run(const char *pol, bool full, struct ru_out *o)
{
	static char lib[2048];
	const struct omcid_library *l;
	const struct omcid_persona *d, *a = NULL;
	char why[192] = "";
	struct mib *mb;
	u8 thr[2] = { 0, 0 }, one = 1, s0;
	const struct omcid_asked_row *lr;
	memset(o, 0, sizeof *o);
	memset(o->r, 0xff, sizeof o->r);
	o->ledger = 0xff;
	snprintf(lib, sizeof lib, RA_LIBP(RU_SHA, "%s", ""), pol);
	l = ra_load(lib, RA_TAB(RU_SHA, ", 'actions': 264"));
	d = ra_in(l, "c2t");
	if (d)
		a = omcid_library_attach(d, why, sizeof why);
	if (!a || !ra_env(a, true)) {
		SAY("  " RU "%s: %s\n", pol, l && !l->loaded ? l->error : why);
		omcid_test_lib_sweep();
		return false;
	}
	mb = omcid_test_cli_mib();
	omcid_asked_reset();
	o->outside = !omcid_persona_known(RU_CLS) && mib_class_lookup(mb, RU_CLS) && mib_me_find(mb, 263, RU_INST);
	o->in_set = omcid_persona_known(65031);
	o->denied = omcid_persona_class_denied(RU_CLS);
	o->up263 = ru_uploaded(mb, 263, RU_INST);
	s0 = mib_data_sync_get(mb);
	if (full) {
		o->r[0] = ra_req(OMCI_ACT_GET, RU_CLS, RU_INST, RU_MASK, NULL, 0);
		o->bare[0] = ru_bare();
	}
	o->r[1] = ra_req(OMCI_ACT_CREATE, RU_CLS, RU_INST, 0, thr, 2);
	o->bare[1] = ru_bare();
	o->made = mib_me_find(mb, RU_CLS, RU_INST) != NULL;
	o->kept = omcid_accept_kind(RU_CLS, RU_INST, NULL) != 0;
	lr = ru_ledger(RU_CLS, OMCI_ACT_CREATE);
	o->ledger = lr ? lr->kind : 0xff;
	o->r[2] = ra_req(OMCI_ACT_GET, RU_CLS, RU_INST, RU_MASK, NULL, 0);
	o->bare[2] = ru_bare();
	if (full) {
		o->r[3] = ra_req(OMCI_ACT_SET, RU_CLS, RU_INST, 0x4000, thr, 2);
		o->bare[3] = ru_bare();
		o->r[4] = ra_req(OMCI_ACT_DELETE, RU_CLS, RU_INST, 0, NULL, 0);
		o->bare[4] = ru_bare();
		o->gone = mib_me_find(mb, RU_CLS, RU_INST) == NULL;
		o->sync = (int)mib_data_sync_get(mb) - (int)s0;
		/* the control: a class IN the set keeps the module's own answer whatever the word — its Create is kept */
		(void)ra_req(OMCI_ACT_CREATE, 65031, 1, 0, &one, 1);
		o->ctl_kept = mib_me_find(mb, 65031, 1) || omcid_accept_kind(65031, 1, NULL) != 0;
	}
	if (!full)
		o->sync = (int)mib_data_sync_get(mb) - (int)s0;
	o->ok = true;
	ra_end();
	omcid_test_lib_sweep();
	return true;
}

static void ru_say(const char *what, const struct ru_out *o)
{
	SAY("  " RU "%s: outside %d in_set %d denied %d up263 %d | Get %u%s Create %u%s Get %u%s Set %u%s Delete %u%s | made %d kept %d "
	    "gone %d ctl %d sync %+d ledger %u\n", what, o->outside, o->in_set, o->denied, o->up263, o->r[0], o->bare[0] ? "." : "+",
	    o->r[1], o->bare[1] ? "." : "+", o->r[2], o->bare[2] ? "." : "+", o->r[3], o->bare[3] ? "." : "+", o->r[4],
	    o->bare[4] ? "." : "+", o->made, o->kept, o->gone, o->ctl_kept, o->sync, o->ledger);
}

/* the vocabulary: create_unknown_class's words after its first ARE unknown_class's, in order (OMCID_CU_x = OMCID_UC_x + 1:
 * omcid_policy_unknown_word reads them so) */
static void t_request_unknown_words(void)
{
	char a[16], b[16];
	u32 i, n = 0;
	bool same = profile_list_item(PROFILE_POLICY[PP_CREATE_UNKNOWN_CLASS].words, 0, a, sizeof a) && str_eq(a, "unknown_class");
	for (i = 0; profile_list_item(PROFILE_POLICY[PP_UNKNOWN_CLASS].words, i, a, sizeof a); i++, n++)
		same = same && profile_list_item(PROFILE_POLICY[PP_CREATE_UNKNOWN_CLASS].words, i + 1u, b, sizeof b) && str_eq(a, b);
	same = same && !profile_list_item(PROFILE_POLICY[PP_CREATE_UNKNOWN_CLASS].words, n + 1u, b, sizeof b);
	expect(same && n == 3u && profile_policy_word(&PROFILE_POLICY[PP_UNKNOWN_CLASS], "0") == OMCID_UC_0 &&
	       profile_policy_word(&PROFILE_POLICY[PP_UNKNOWN_CLASS], "4") == OMCID_UC_4 &&
	       profile_policy_word(&PROFILE_POLICY[PP_CREATE_UNKNOWN_CLASS], "unknown_class") == OMCID_CU_AS_UNKNOWN &&
	       profile_policy_word(&PROFILE_POLICY[PP_CREATE_UNKNOWN_CLASS], "default") == OMCID_CU_DEFAULT &&
	       profile_policy_word(&PROFILE_POLICY[PP_CREATE_UNKNOWN_CLASS], "4") == OMCID_CU_4 &&
	       profile_policy_word(&PROFILE_POLICY[PP_CREATE_UNKNOWN_CLASS], "0") == OMCID_CU_0,
	       RU "the vocabulary: unknown_class default | 4 | 0; create_unknown_class unknown_class, then unknown_class's three "
	       "words in their order");
}
OMCID_UTEST(t_request_unknown_words);

/* a Get, a Create, a Get, a Set and a Delete of 312 #0x8001 under unknown_class default, 4 and 0 (create_unknown_class unstated) */
static void t_request_unknown_each(void)
{
	struct ru_out d, f, z;
	bool okd = ru_run("", true, &d);
	bool okf = ru_run("'policy': {'unknown_class': '4'}, ", true, &f);
	bool okz = ru_run("'policy': {'unknown_class': '0'}, ", true, &z);
	expect(okd && okf && okz && d.outside && f.outside && z.outside && d.in_set && f.in_set && z.in_set,
	       RU "the synthetic model's class set (65030-65032) leaves out 312, which omcid models, and holds 65031");
	expect(okd && !d.denied && d.up263 && d.r[0] != OMCI_MR_OK && d.r[1] == OMCI_MR_OK && d.made && d.r[2] == OMCI_MR_OK &&
	       !d.bare[2] && d.r[3] == OMCI_MR_OK && d.r[4] == OMCI_MR_OK && d.gone && d.ctl_kept,
	       RU "default: the module's own answers — the Get before any Create refused, the Create makes the ME, its Get answers its "
	       "attributes, the Set and the Delete carried out; an ME of a class outside the set (ANI-G #0x8001) is uploaded");
	expect(okf && f.denied && !f.up263 && f.r[0] == OMCI_MR_UNKNOWN_ME && f.r[1] == OMCI_MR_UNKNOWN_ME &&
	       f.r[2] == OMCI_MR_UNKNOWN_ME && f.r[3] == OMCI_MR_UNKNOWN_ME && f.r[4] == OMCI_MR_UNKNOWN_ME && !f.made && !f.kept &&
	       f.sync == 0 && f.ctl_kept,
	       RU "4: the Get, the Create, the Get, the Set and the Delete each answered 4, nothing made or kept, the data sync "
	       "unmoved, no ME of the class in the upload; a class in the set keeps its own answer");
	expect(okz && z.denied && !z.up263 && z.r[0] == OMCI_MR_OK && z.bare[0] && z.r[1] == OMCI_MR_OK && z.bare[1] && !z.made &&
	       !z.kept && z.r[2] == OMCI_MR_OK && z.bare[2],
	       RU "0: the Get answered 0 with mask 0 and nothing else; the Create answered 0, no ME made, nothing kept; the Get after "
	       "it 0 with mask 0 (the household ONT's answer to FEC PM 312)");
	expect(okz && z.r[3] == OMCI_MR_OK && z.bare[3] && z.r[4] == OMCI_MR_OK && z.bare[4] && z.sync == 3 &&
	       z.ledger == OMCID_ASK_AS_OEM && z.ctl_kept,
	       RU "0: the Set and the Delete answered 0, nothing carried out; the three writes counted in the MIB data sync; the "
	       "ledger reads the answer as the stock ONT's own (as_oem); a class in the set keeps its own answer");
	if (!okd || !okf || !okz || d.denied || !d.up263 || !f.denied || f.up263 || !z.denied || z.up263 || z.sync != 3 ||
	    f.sync || d.r[1] || z.r[1] || f.r[1] != 4) {
		ru_say("default", &d);
		ru_say("4", &f);
		ru_say("0", &z);
	}
}
OMCID_UTEST(t_request_unknown_each);

/* a Create then a Get under every pair of words: unknown_class {default, 4, 0} x create_unknown_class {unstated, default, 4, 0}
 * — the Create answered by the Create's own word where it states one, else by unknown_class; the Get always by unknown_class */
static void t_request_unknown_create(void)
{
	static const char *const UW[3] = { "default", "4", "0" };
	static const char *const CW[4] = { NULL, "default", "4", "0" };
	u32 bad = 0, n = 0;
	for (u32 u = 0; u < 3u; u++)
		for (u32 c = 0; c < 4u; c++) {
			struct ru_out o;
			char pol[160], name[240];
			u32 e = CW[c] ? c - 1u : u;   /* the Create's word (OMCID_UC_*) */
			bool create, get;
			if (CW[c])
				snprintf(pol, sizeof pol, "'policy': {'unknown_class': '%s', 'create_unknown_class': '%s'}, ", UW[u], CW[c]);
			else
				snprintf(pol, sizeof pol, "'policy': {'unknown_class': '%s'}, ", UW[u]);
			n++;
			if (!ru_run(pol, false, &o)) {
				bad++;
				expect(0, RU "a Create then a Get: the synthetic library attaches");
				continue;
			}
			create = e == OMCID_UC_DEFAULT ? o.r[1] == OMCI_MR_OK && o.made :
				 e == OMCID_UC_4 ? o.r[1] == OMCI_MR_UNKNOWN_ME && !o.made && !o.kept :
						   o.r[1] == OMCI_MR_OK && o.bare[1] && !o.made && !o.kept;
			get = u == OMCID_UC_4 ? o.r[2] == OMCI_MR_UNKNOWN_ME :
			      u == OMCID_UC_0 ? o.r[2] == OMCI_MR_OK && o.bare[2] :
			      o.made ? o.r[2] == OMCI_MR_OK && !o.bare[2] : o.r[2] != OMCI_MR_OK;
			snprintf(name, sizeof name, RU "unknown_class %s, create_unknown_class %s: the Create answered %s, the Get after it "
				 "%s", UW[u], CW[c] ? CW[c] : "unstated (as unknown_class)",
				 e == OMCID_UC_DEFAULT ? "by the module (the ME made)" : e == OMCID_UC_4 ? "4, nothing made" :
				 "0, nothing made", u == OMCID_UC_4 ? "4" : u == OMCID_UC_0 ? "0 with mask 0" : "by the module");
			expect(create && get, name);
			if (!create || !get) {
				bad++;
				ru_say(pol, &o);
			}
		}
	expect(n == 12u && !bad, RU "a Create then a Get: every pair of words (12) answers as its words say");
}
OMCID_UTEST(t_request_unknown_create);

/*@ AN OWN RULE (`unsupported` refuse | success) reads the class set only where the policy answers a class outside it by a word of
 * its own (W1334 §5.5 (C)): unsupported success + unknown_class 0 (the household ONT's two statements) — the Create of 312 answered
 * 0 with nothing made, its Get 0 with mask 0 (without the set read the class is the module's: the ME made, its Get its values);
 * unsupported refuse + create_unknown_class 4 alone — the Create answered 4 (without the set read: made) */
static void t_request_unknown_own_rule(void)
{
	struct ru_out s, f;
	bool oks = ru_run("'unsupported': 'success', 'policy': {'unknown_class': '0'}, ", false, &s);
	bool okf = ru_run("'unsupported': 'refuse', 'policy': {'create_unknown_class': '4'}, ", false, &f);
	expect(oks && s.outside && s.r[1] == OMCI_MR_OK && s.bare[1] && !s.made && s.r[2] == OMCI_MR_OK && s.bare[2],
	       RU "own rule: unsupported success with unknown_class 0 reads the class set — the Create of 312 answered 0, nothing "
	       "made; its Get 0 with mask 0");
	expect(okf && f.outside && f.r[1] == OMCI_MR_UNKNOWN_ME && !f.made,
	       RU "own rule: unsupported refuse with create_unknown_class 4 alone reads the class set — the Create of 312 answered 4, "
	       "nothing made");
	if (!oks || !okf || s.made || f.made || s.r[1] || f.r[1] != 4) {
		ru_say("success + 0", &s);
		ru_say("refuse + create 4", &f);
	}
}
OMCID_UTEST(t_request_unknown_own_rule);

/* THE OWNER'S ITEMS (the custom profile's `list policy`, through omcid_cfg_resolve as the daemon reads its options): over the
 * G-010G-R (unknown_class 4) the items unknown_class=0 and create_unknown_class=4 each replace their one slot, and the item
 * create_unknown_class=unknown_class puts the Create back under unknown_class */
static void t_request_unknown_items(void)
{
#define RU_ID { "gpon.onu.vendor_id", "ALCL" }, { "gpon.onu.equipment_id", "G-010G-R" }, { "gpon.onu.persona", "u_ru" }, \
	{ "gpon.u_ru", "profile" }
	static const struct ra_kv BOTH[] = { RU_ID, { "gpon.u_ru.policy", "unknown_class=0 create_unknown_class=4" },
					     { NULL, NULL } };
	static const struct ra_kv BACK[] = { RU_ID, { "gpon.u_ru.policy", "create_unknown_class=unknown_class" }, { NULL, NULL } };
#undef RU_ID
	static struct omcid_profile p, q;
	omcid_test_lib_sweep();
	ra_resolved(BOTH, &p);
	ra_resolved(BACK, &q);
	expect(p.base && str_eq(p.base->name, "g010g_r") && p.policy.slot[OMCID_POL_UNKNOWN_CLASS] == OMCID_UC_0 &&
	       p.policy.slot[OMCID_POL_CREATE_UNKNOWN_CLASS] == OMCID_CU_4 &&
	       p.policy.slot[OMCID_POL_ABSENT_ACTION] == OMCID_AA_2 &&
	       omcid_policy_unknown_word(&p.policy, OMCI_ACT_CREATE) == OMCID_UC_4 &&
	       omcid_policy_unknown_word(&p.policy, OMCI_ACT_GET) == OMCID_UC_0 &&
	       q.policy.slot[OMCID_POL_UNKNOWN_CLASS] == OMCID_UC_4 &&
	       q.policy.slot[OMCID_POL_CREATE_UNKNOWN_CLASS] == OMCID_CU_AS_UNKNOWN &&
	       omcid_policy_unknown_word(&q.policy, OMCI_ACT_CREATE) == OMCID_UC_4,
	       RU "the owner's items over the G-010G-R: unknown_class=0 and create_unknown_class=4 each replace their slot (a Create "
	       "4, any other request 0; absent_action 2 kept); create_unknown_class=unknown_class answers a Create as unknown_class");
	if (p.policy.slot[OMCID_POL_UNKNOWN_CLASS] != OMCID_UC_0 || p.policy.slot[OMCID_POL_CREATE_UNKNOWN_CLASS] != OMCID_CU_4)
		SAY("  " RU "items: base %s, unknown_class %u, create_unknown_class %u | back %u %u\n", p.base ? p.base->name : "-",
		    p.policy.slot[OMCID_POL_UNKNOWN_CLASS], p.policy.slot[OMCID_POL_CREATE_UNKNOWN_CLASS],
		    q.policy.slot[OMCID_POL_UNKNOWN_CLASS], q.policy.slot[OMCID_POL_CREATE_UNKNOWN_CLASS]);
}
OMCID_UTEST(t_request_unknown_items);

/*@ ================================================================================================================================
 * C6 — THE UPLOAD IS THE INSTANCES' (W1334 part C6, W1427 V2; omcid_persona.c omcid_persona_class_denied): under unknown_class 4
 * or 0 the word decides the ANSWERS to a class outside the stock ONT's class set; the MIB upload holds a class's MEs wherever the
 * model in force gives the class instances — a row in force states it, or its not_decoded names it while the statement is whole.
 * The model is the synthetic synth_rows (src/presets/test/compiled: rows of 7 #0 / #1 of evidence `model`, provisional rows
 * elsewhere, not_decoded 48), its rows document read with ONE more not_decoded class, OLT-G 131 (the module's handler group keeps
 * it; the VEIP template holds #0), as a planted copy of the compiled file; the MIB built on the module's VEIP template. Three
 * classes outside the synthetic class set, each the module's: 7 (a row states it), 131 (not_decoded names it), 278 (neither).
 * Checks named "request unknown: upload …" */
#define RU_SYN "src/presets/test/compiled/"
/* the compiled synthetic library read from the disk, but: its index with one more blank (another text = a library of its own,
 * with THIS reader, never one an earlier test loaded the same files into) and synth_rows' rows document with not_decoded [48, 131].
 * With g_up_tab (t_request_unknown_upload_mode) the index names its table document by ANOTHER binary's sha256 (the loader keeps a
 * table it read by that key: the plant must never serve the other tests) and that document, read from the compiled one, states
 * class 7 in mode b alone — known in known_classes, a `known: false` entry for mode a (the G-010G-D's 441 in mode dasan, its own
 * table document's shape) */
#define UP_SHA "687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f"
#define UP_SHA6 "c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6c6"
static bool g_up_tab;
/*@ W1440 S1: the library is read with synth_rows BY NAME ONLY (omcid_test_syn_by_name) but for the identity cases, which read
 * the compiled automatic one (the debt shape) — g_up_auto, set by up_run for a configuration naming the test key test.automatic */
static bool g_up_auto;
static bool up_sub(char *buf, long *n, u32 cap, const char *old, const char *with)
{
	size_t lo = strlen(old), lw = strlen(with);
	char *at = strstr(buf, old);
	if (!at || strstr(at + 1, old) || (size_t)*n + lw - lo >= cap)
		return false;
	memmove(at + lw, at + lo, (size_t)*n - (size_t)(at - buf) - lo + 1u);
	memcpy(at, with, lw);
	*n += (long)lw - (long)lo;
	return true;
}
/* every occurrence of one 64-digit sha by another (the same length): their count */
static u32 up_sha(char *buf, const char *old, const char *with)
{
	u32 k = 0;
	for (char *at = strstr(buf, old); at; at = strstr(at + 64, old), k++)
		memcpy(at, with, 64);
	return k;
}
static long up_read(void *user, const char *path, char *buf, u32 cap)
{
	size_t len = strlen(path), sl = sizeof "mib_rows/synth_rows.json" - 1u, st = sizeof "oem_tables/" UP_SHA6 ".json" - 1u;
	bool tab = g_up_tab && len >= st && str_eq(path + len - st, "oem_tables/" UP_SHA6 ".json");
	long n = tab ? omcid_test_lib_read(user, RU_SYN "oem_tables/" UP_SHA ".json", buf, cap) : omcid_test_lib_read(user, path, buf, cap);
	if (n <= 0)
		return n;
	if (!g_up_auto && str_eq(path, RU_SYN "personas.json")) {
		if (!omcid_test_syn_by_name(buf, cap))
			return -EIO;
		n = (long)strlen(buf);
	}
	if (str_eq(path, RU_SYN "personas.json") && (u32)n + 2u < cap) {
		if (g_up_tab)
			(void)up_sha(buf, UP_SHA, UP_SHA6);
		memcpy(buf + n, g_up_tab ? "  " : " ", g_up_tab ? 3u : 2u);
		return n + (g_up_tab ? 2 : 1);
	}
	if (len >= sl && str_eq(path + len - sl, "mib_rows/synth_rows.json"))
		(void)up_sub(buf, &n, cap, "\"not_decoded\":[48]", "\"not_decoded\":[48,131]");   /* (not planted: a BROKEN PROBE) */
	else if (tab && up_sha(buf, UP_SHA, UP_SHA6) == 1u &&
		 up_sub(buf, &n, cap, "\"known_classes\":{\"v\":[46,", "\"known_classes\":{\"v\":[7,46,"))
		(void)up_sub(buf, &n, cap, "\"classes\":[{\"class\":46,", "\"classes\":[{\"class\":7,\"known\":false,\"mode\":\"a\"},"
			     "{\"class\":46,");
	return n;
}

/* the model in force's rows document names 131 not_decoded (the plant read, whatever the rows' state) */
static bool up_planted(void)
{
	const struct omcid_persona *d = omcid_persona_get();
	for (u32 i = 0; d && d->inst && i < d->inst->nnot_decoded; i++)
		if (d->inst->not_decoded[i] == 131u)
			return true;
	return false;
}

struct up_out {
	bool ok, outside, has[3], up[3];
};
static const u16 UP_CLS[3] = { 7, 131, 278 };   /* a row states it · not_decoded names it · neither */

/* the synthetic library with the planted rows document, the profile UCI resolves to set in force, the daemon's MIB on the VEIP
 * template as the OLT's: is each class's first ME in the upload */
static bool up_run(const struct ra_kv *uci, struct up_out *o)
{
	static struct omcid_profile p;
	struct mib *m;
	memset(o, 0, sizeof *o);
	omcid_test_lib_sweep();
	g_up_auto = false;
	for (const struct ra_kv *q = uci; q && q->k; q++)
		g_up_auto = g_up_auto || str_eq(q->k, "test.automatic");
	(void)omcid_library_refresh(RU_SYN "personas.json", "src/presets/test/lib_rows/persona/", NULL, up_read, NULL, NULL);
	ra_resolved(uci, &p);
	omcid_profile_set(&p);
	if (!omcid_persona_get() || !str_eq(omcid_persona_get()->name, "synth_rows") ||
	    !omcid_test_cli_env("mibs/data_1v_8q.ini")) {
		SAY("  " RU "upload: the synthetic model did not build (persona %s)\n",
		    omcid_persona_get() ? omcid_persona_get()->name : "none");
		omcid_profile_set(NULL);
		omcid_test_lib_sweep();
		return false;
	}
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	m = omcid_test_cli_mib();
	o->ok = up_planted();
	o->outside = true;
	for (u32 i = 0; i < 3u; i++) {
		const struct me *x = mib_me_next(m, UP_CLS[i], NULL);
		o->outside = o->outside && !omcid_persona_known(UP_CLS[i]);
		o->has[i] = x != NULL;
		o->up[i] = x && ru_uploaded(m, UP_CLS[i], x->instance);
	}
	omcid_test_cli_env_end();
	omcid_profile_set(NULL);
	omcid_olt_reset();
	omcid_test_lib_sweep();
	return o->ok;
}

static void up_say(const char *what, const struct up_out *o)
{
	SAY("  " RU "upload %s: planted %d outside %d | 7 %d/%d 131 %d/%d 278 %d/%d (in the MIB / uploaded)\n", what, o->ok, o->outside,
	    o->has[0], o->up[0], o->has[1], o->up[1], o->has[2], o->up[2]);
}

/* by name, automatic (the provisional rows held: the statement not whole), and by name with every row set aside by the owner
 * (-model.instances), each under the owner's item unknown_class=W; and by name with no word (the control: every ME uploaded) */
static void t_request_unknown_upload(void)
{
#define UP_NAMED(w) { "gpon.onu.persona", "u_up" }, { "gpon.u_up", "profile" }, { "gpon.u_up.base", "synth_rows" }, \
	{ "gpon.u_up.policy", "unknown_class=" w }
#define UP_AUTO(w) { "gpon.onu.vendor_id", "SYNT" }, { "gpon.onu.equipment_id", "SYNTH-ROWS" }, { "test.automatic", "1" }, \
	{ "gpon.onu.persona", "u_up" }, \
	{ "gpon.u_up", "profile" }, { "gpon.u_up.policy", "unknown_class=" w }
	static const struct ra_kv N4[] = { UP_NAMED("4"), { NULL, NULL } }, N0[] = { UP_NAMED("0"), { NULL, NULL } };
	static const struct ra_kv A4[] = { UP_AUTO("4"), { NULL, NULL } }, A0[] = { UP_AUTO("0"), { NULL, NULL } };
	static const struct ra_kv S4[] = { UP_NAMED("4"), { "gpon.u_up.fact", "-model.instances" }, { NULL, NULL } };
	static const struct ra_kv S0[] = { UP_NAMED("0"), { "gpon.u_up.fact", "-model.instances" }, { NULL, NULL } };
	static const struct ra_kv ND[] = { { "gpon.onu.persona", "synth_rows" }, { NULL, NULL } };
#undef UP_NAMED
#undef UP_AUTO
	static const struct { const struct ra_kv *uci; const char *what; bool up[3]; } C[] = {
		{ ND, "by name, no word (the control)", { true, true, true } },
		{ N4, "by name, unknown_class 4", { true, true, false } },
		{ N0, "by name, unknown_class 0", { true, true, false } },
		{ A4, "chosen by its identity (provisional rows held), unknown_class 4", { true, false, false } },
		{ A0, "chosen by its identity (provisional rows held), unknown_class 0", { true, false, false } },
		{ S4, "by name, every row set aside (-model.instances), unknown_class 4", { false, false, false } },
		{ S0, "by name, every row set aside (-model.instances), unknown_class 0", { false, false, false } },
	};
	for (u32 i = 0; i < ARRAY_LEN(C); i++) {
		struct up_out o;
		char name[300];
		bool ok = up_run(C[i].uci, &o), pre = ok && o.has[0] && o.has[1] && o.has[2] && (i == 0 || o.outside);
		bool got = pre && o.up[0] == C[i].up[0] && o.up[1] == C[i].up[1] && o.up[2] == C[i].up[2];
		snprintf(name, sizeof name, RU "upload, %s: 7 (a row states it) %s, 131 (not_decoded names it) %s, 278 (neither) %s",
			 C[i].what, C[i].up[0] ? "uploaded" : "held out", C[i].up[1] ? "uploaded" : "held out",
			 C[i].up[2] ? "uploaded" : "held out");
		if (!pre)
			SAY("  " RU "upload: BROKEN PROBE — %s: the rows document %s, the three classes %s the MIB and %s the class set\n",
			    C[i].what, ok ? "planted" : "NOT planted", o.has[0] && o.has[1] && o.has[2] ? "in" : "NOT ALL in",
			    o.outside ? "outside" : "NOT ALL outside");
		expect(got, name);
		if (!got)
			up_say(C[i].what, &o);
	}
}
OMCID_UTEST(t_request_unknown_upload);

/*@ A CLASS SET PER MODE (the G-010G-D's 160 / 441: W1365 §9.3, §9.7 — the firmware makes them and its upload copies them in every
 * mode, while a mode's parser table lacks the class): synth_rows by name under unknown_class 4, its table document planted to state
 * class 7 in mode b alone, its rows stating 7 #0 / #1 with no mode. Mode b (no OLT kept): 7 in the set — uploaded, a Get of 7 #0
 * answered by the module (0). Mode a (an identified OLT kept, not ALCL; the MIB built again): 7 outside the set — STILL uploaded
 * (a row in force states it), and a Get of 7 #0 answered 4: the word decides the answer, the instances the upload */
static void t_request_unknown_upload_mode(void)
{
	static const struct ra_kv N4[] = { { "gpon.onu.persona", "u_up" }, { "gpon.u_up", "profile" },
					   { "gpon.u_up.base", "synth_rows" }, { "gpon.u_up.policy", "unknown_class=4" }, { NULL, NULL } };
	static struct omcid_profile p;
	struct mib *m;
	bool built, kb = false, ka = true, hb = false, ha = false, ub = false, ua = false, u278 = true, pl = false;
	int mb = -1, ma = -1;
	u8 gb = 0xff, ga = 0xff;
	g_up_tab = true;
	omcid_test_lib_sweep();
	(void)omcid_library_refresh(RU_SYN "personas.json", "src/presets/test/lib_rows/persona/", NULL, up_read, NULL, NULL);
	ra_resolved(N4, &p);
	omcid_profile_set(&p);
	built = omcid_persona_get() && str_eq(omcid_persona_get()->name, "synth_rows") && omcid_test_cli_env("mibs/data_1v_8q.ini");
	if (built) {
		m = omcid_test_cli_mib();
		(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
		pl = up_planted();
		mb = omcid_mode_of(omcid_persona_get());
		kb = omcid_persona_known(7);
		hb = mib_me_find(m, 7, 0) != NULL;
		ub = hb && ru_uploaded(m, 7, 0);
		gb = ra_req(OMCI_ACT_GET, 7, 0, 0x8000, NULL, 0);
		/* mode a: an OLT kept (identified, not ALCL) and the MIB built again */
		omcid_test_olt_row(m, "HWTC", NULL);
		omcid_olt_set(m);
		(void)mib_reset_ex(omcid_test_cli_ctx(), m, true);
		(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
		ma = omcid_mode_of(omcid_persona_get());
		ka = omcid_persona_known(7);
		ha = mib_me_find(m, 7, 0) != NULL;
		ua = ha && ru_uploaded(m, 7, 0);
		u278 = mib_me_next(m, 278, NULL) && ru_uploaded(m, 278, mib_me_next(m, 278, NULL)->instance);
		ga = ra_req(OMCI_ACT_GET, 7, 0, 0x8000, NULL, 0);
		omcid_test_cli_env_end();
	}
	omcid_profile_set(NULL);
	omcid_olt_reset();
	omcid_test_lib_sweep();
	g_up_tab = false;
	if (!built || !pl || mb != 1 || ma != 0 || !kb || ka || !hb || !ha)
		SAY("  " RU "upload per mode: BROKEN PROBE — built %d planted %d, mode %d then %d, 7 known %d then %d, 7 #0 in the MIB %d "
		    "then %d\n", built, pl, mb, ma, kb, ka, hb, ha);
	expect(built && pl && mb == 1 && kb && hb && ub && gb == OMCI_MR_OK,
	       RU "upload per mode, mode b (7 in its class set): 7 #0 uploaded, a Get of it answered by the module (0)");
	expect(built && pl && ma == 0 && !ka && ha && ua && ga == OMCI_MR_UNKNOWN_ME && !u278,
	       RU "upload per mode, mode a (7 outside its class set, a mode-free row states it): 7 #0 still uploaded, a Get of it "
	       "answered 4 (the word); 278 (no row) held out");
	if (!ub || !ua || gb != OMCI_MR_OK || ga != OMCI_MR_UNKNOWN_ME || u278)
		SAY("  " RU "upload per mode: mode b uploaded %d Get %u | mode a uploaded %d Get %u, 278 uploaded %d\n", ub, gb, ua, ga, u278);
}
OMCID_UTEST(t_request_unknown_upload_mode);
