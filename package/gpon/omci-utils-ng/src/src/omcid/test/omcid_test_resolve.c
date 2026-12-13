/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_resolve.c — TASKS #734 (W1189 §1.4, package C2): THE RESOLVER IN FORCE — one test per rule R0-R7 of
 * omcid_profile.h, the owner's change rows at their sites, the export's fold. Every test is named t_persona_resolve_*:
 * OMCID_TEST_ONLY=t_persona runs them with the persona tests (make test-omcid-persona), and every check says "persona resolve"
 * (the mutants' group, cli_mutants.py).
 *
 *   t_persona_resolve_r0      the resolved profile is part of the configuration (copied with it); the owner's rows never
 *                             reach the library or its cache
 *   t_persona_resolve_r1      the base: a name, generic, auto (an automatic device only), a name the library lacks
 *   t_persona_resolve_r2      the stack: the owner's option -> the base's own -> the serial's maker code -> none
 *   t_persona_resolve_r3      every scalar, layer by layer: the owner's option -> the base -> the stack -> the module (the label
 *                             values, the software versions, the OMCC version, the TM option, the padding, the card identity,
 *                             the IOP mask, the answer rule, the Dying Gasp rule); a refused owner's value falls to the next
 *   t_persona_resolve_halves  THE ONE WALK KEEPS BOTH HALVES of every row (W1334 §5.8, W1419 P2, P3 (a)): the owner's statement
 *                             and what the layers under him give in force (his switches counted) beside what is in force, and
 *                             THE comparison of the two; the policy before his items; his fact switches as written
 *   t_persona_resolve_r4      the shape's one source: a named template (the base stays in force, its sinks do not), the base's
 *                             own, the module's (the one the base names, the automatic one by the base's port type)
 *   t_persona_resolve_shape_halves  THE SHAPE STEP KEEPS BOTH HALVES of its five rows (part O5a (3b)): the owner's option
 *                             (taken as the step reads it, or refused), what the base gives under him — in force: never the base's
 *                             slot / IP hosts under a text he names —, the comparison made once (the template's by its SOURCE:
 *                             a named text is never the base's, auto.ini is), and owner.json's state reading it
 *   t_persona_resolve_r5      the answer facts and the owner's rows AT THEIR SITES, through the real dispatcher: a quirk row, a
 *                             class row, an attribute row, an answer row before every other path (then the library's fixed
 *                             answers), the ledger's `owner` kind; a refused row costs no other
 *   t_persona_resolve_r6      evidence: an automatic base and every stack hold a provisional fact back, a base chosen by name
 *                             applies it, a +row applies it, a -row sets any fact aside; how each fact row is judged
 *   t_persona_resolve_r7      credentials, delivery and hardware never resolve from a profile
 *   t_persona_resolve_notjones  the tester's configuration (PTIN / GR241AG, persona fgw6) and a hand-edit change row, each as
 *                             the OLT reads it (Get of ONU-G / ONU2-G / ME 7 through the dispatcher)
 *   t_persona_resolve_export  the export folds every change into ONE device entry THE loader takes, and that entry — the shipped
 *                             one gone, only the credentials left — resolves to the key it was made from
 *   t_persona_resolve_shape_slots  off its own text a base's sinks and router point apply under NO evidence (every shipped
 *                             device stating either, confirmed or provisional, and its installed copy): neither in force, the
 *                             export carries neither and loads, the OLT's ext-VLAN on the module's VEIP is driven
 *   t_persona_resolve_library the library document (library.json): every device and family, each entry against its model (its
 *                             cells, family, service point), the row grammar's words; an installed model's entry lists what
 *                             the module derives of it, nothing it holds (on the host with OMCID_STATUS_JSON: the fixture
 *                             `make test-omcid-status` hands status_check.py)
 */
#include "omcid_test.h"
#include "omcid_config.h"
#include "omcid_profile.h"
#include "omcid_persona.h"
#include "omcid_library.h"
#include "omcid_asked.h"
#include "omcid_oltreq.h"
#include "omcid_svc.h"
#include "omcid_equip.h"
#include "omcid_table.h"
#include "omcid_rbjson.h"
#include "omcid_ubusapi.h"
#include "../common/omng_prof_rows.h"
#include "../common/profile_fields.h"
#include "../common/gpon_keys.h"    /*@ GK_CMP_*: the cell loop's `same` (W1419 P2) */
#include "omcid_reload.h"            /* choosing a kept copy, by the reload's own plan */ /*@ W1230 */
#include "omcid_overlay.h"           /* the ext-VLAN rows laid on the VEIP */ /*@ W1334 part O6f */
#include "omcid_olt.h"               /* the kept OLT reset after the synthetic rows model */ /*@ W1334 part O10 */
#include "json/json.h"
#include "str/str.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(__mips__)
#include <sys/stat.h>
#endif

/* ------------------------------------------------------------------------------------------------ a configuration */
struct rkv { const char *k, *v; };
static const struct rkv *g_uci, *g_env;
static long r_uci(void *user, const char *path, char *out, u32 cap)
{
	(void)user;
	for (const struct rkv *p = g_uci; p && p->k; p++)
		if (str_eq(p->k, path))
			return (long)strlcpy(out, p->v, cap);
	return -1;
}
static int r_env(void *user, const char *name, char *out, u32 cap)
{
	(void)user;
	for (const struct rkv *p = g_env; p && p->k; p++)
		if (str_eq(p->k, name)) {
			strlcpy(out, p->v, cap);
			return 0;
		}
	return -16;
}
static bool r_file(void *user, const char *path)
{
	(void)user;
	return !strncmp(path, "/etc/mibs/", 10);
}
static void rv(struct omcid_cfg *c, const struct rkv *uci, const struct rkv *env)
{
	struct omcid_cfg_io io = { NULL, r_uci, r_env, r_file, NULL, 0 };
	g_uci = uci;
	g_env = env;
	omcid_cfg_resolve(c, 0, &io);
}
static bool has_word(const struct omcid_cfg *c, const char *o, const char *v)
{
	for (int i = 0; i + 1 < c->argc; i++)
		if (str_eq(c->argv[i], o) && str_eq(c->argv[i + 1], v))
			return true;
	return false;
}
#define END { NULL, NULL }

/* ------------------------------------------------------------------------------------------------ a small library
 * dv: an AUTOMATIC device (TEST / DEV…) with every scalar a base can give, facts of evidence model and PROVISIONAL ones (held);
 * dm: names a module template and its slot / IP hosts; du: names the VEIP port type (prx126); dt: a template device (the
 * FGW6's template) with a sink and a router point; sx: a stack with a maker fact, provisional ones and a provisional OMCC
 * version; sy: a stack with a maker OMCC version */
static const char LIB[] =
	"{'format': 4, 'devices': ["
	"{'name': 'dv', 'label': 'Dev', 'evidence': 'model', 'match': [{'vendor_id': 'TEST', 'equipment_id_prefix': 'DEV'}], "
	"'family': 'sx', 'label_values': {'vendor_id': 'TEST', 'equipment_id': 'DEVMODEL', 'ont_version': 'DV1'}, 'sw_images': ["
	"{'image': 0, 'version': '53572d4100000000000000000000'}, {'image': 1, 'version': '53572d4200000000000000000000'}], "   /* SW-A, SW-B */
	"'omcc': 150, 'tm_option': 2, 'ident_pad': 'space', 'cp_hw_ver_sync': '1', 'iop_mask': 5, "
	"'dying_gasp': false, 'policy': {'behaviours': ['ani_g_test_any_select']}, "
	"'refusals': [{'class': 300, 'actions': ['get'], 'result': 3}, {'class': 301, 'actions': ['get'], 'result': 3, 'evidence': "
	"'provisional'}], "
	"'fixed_answers': [{'class': 310, 'action': 'get', 'result': 6}, {'class': 311, 'action': 'get', 'result': 6, 'evidence': "
	"'provisional'}, {'class': 312, 'action': 'set', 'result': 2}, {'class': 312, 'action': 'set', 'mask': 128, 'result': 0}], "
	"'evidence_from': ['recording'], "
	"'absent_classes': {'v': [320], 'evidence': 'provisional'}}, "
	"{'name': 'dm', 'label': 'Dev module template', 'module_mib': 'data_1v_8q.ini', 'pon_slot': 7, 'ip_hosts': 3}, "
	"{'name': 'du', 'label': 'Dev veip', 'uni_type': 'veip', 'veip_layout': 'prx126'}, "
	"{'name': 'dt', 'label': 'Dev template', 'evidence': 'model', 'match': [{'vendor_id': 'TEST', 'equipment_id_prefix': 'TPL'}], "
	"'mib': 'fgw6.ini', 'unsupported': 'success', 'sink_classes': [329], 'router_point': 11, "
	"'classes': [{'class': 65400, 'name': 'Vendor class', 'attrs': [{'n': 1, 'size': 2, 'access': 'RW'}]}]}"
	"], 'families': ["
	"{'name': 'sx', 'label': 'SX', 'maker': 'MX', 'software': 'sx stack', 'maker_codes': ['SXSX'], "
	"'cells': {'257.2': {'v': 133, 'evidence': 'provisional'}}, 'policy': {'v': {'unknown_class': '4'}, 'evidence': 'maker'}, "
	"'known_classes': {'v': [11, 256, 257, 263], 'evidence': 'provisional'}, "
	"'fixed_answers': [{'class': 330, 'action': 'get', 'result': 2, 'evidence': 'maker'}]}, "
	"{'name': 'sy', 'label': 'SY', 'maker': 'MY', 'software': 'sy stack', 'maker_codes': ['SYSY'], 'cells': {'257.2': {'v': 129, "
	"'evidence': 'maker'}}}"
	"]}";

/* the small library, current (THE loader, omcid_test_lib_load) until small_end */
static bool small_use(void)
{
	static char t[sizeof LIB];
	const struct omcid_library *l;
	memcpy(t, LIB, sizeof LIB);
	for (char *s = t; *s; s++)
		if (*s == '\'')
			*s = '"';
	omcid_test_lib_sweep();
	l = omcid_test_lib_load(t, NULL, NULL, NULL);
	if (!l || !l->loaded) {
		SAY("  persona resolve: the small library: %s\n", l ? l->error : "no memory");
		omcid_test_lib_sweep();
		return false;
	}
	return true;
}
static void small_end(void)
{
	omcid_test_lib_sweep();
}

#define ID(v, e) { "gpon.onu.vendor_id", v }, { "gpon.onu.equipment_id", e }
static const struct rkv SN_SX[] = { { "nSerial", "SXSX0000A001" }, END };
static const struct rkv SN_SY[] = { { "nSerial", "SYSY0000A001" }, END };

/* ------------------------------------------------------------------------------------------------ a model that LEAVES
 * dl names the family sz and leaves two of its facts (its fixed answers, its refusals); dk is the same
 * model without `leaves`. sz states a policy, a fixed answer and a refusal, each at maker evidence (none held) */ /*@ W1334 §5.6 (part O4b) */
static const char LIB_LEAVES[] =
	"{'format': 4, 'devices': ["
	"{'name': 'dl', 'label': 'Dev leaves', 'evidence': 'model', 'family': 'sz', 'leaves': ['fixed_answers', 'refusals']}, "
	"{'name': 'dk', 'label': 'Dev keeps', 'evidence': 'model', 'family': 'sz'}"
	"], 'families': ["
	"{'name': 'sz', 'label': 'SZ', 'maker': 'MZ', 'software': 'sz stack', 'maker_codes': ['SZSZ'], "
	"'policy': {'v': {'unknown_class': '4'}, 'evidence': 'maker'}, "
	"'fixed_answers': [{'class': 330, 'action': 'get', 'result': 2, 'evidence': 'maker'}], "
	"'refusals': [{'class': 331, 'actions': ['get'], 'result': 3, 'evidence': 'maker'}]}"
	"]}";
static bool leaves_use(void)
{
	static char t[sizeof LIB_LEAVES];
	const struct omcid_library *l;
	memcpy(t, LIB_LEAVES, sizeof LIB_LEAVES);
	for (char *s = t; *s; s++)
		if (*s == '\'')
			*s = '"';
	omcid_test_lib_sweep();
	l = omcid_test_lib_load(t, NULL, NULL, NULL);
	if (!l || !l->loaded) {
		SAY("  persona resolve leaves: the library: %s\n", l ? l->error : "no memory");
		omcid_test_lib_sweep();
		return false;
	}
	return true;
}

/* ================================================================================================ R0 */
static void t_persona_resolve_r0(void)
{
	static struct omcid_cfg a, b, c;
	static const struct rkv u0[] = { ID("PTIN", "GR141IG"), END };
	static const struct rkv u1[] = { ID("PTIN", "GR141IG"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.class", "336=absent" }, { "gpon.u_t.attr", "278.4=r" }, { "gpon.u_t.answer", "257.get=6 65300.set.3=0" }, { "gpon.u_t.policy", "unknown_class=4 cp_type_any=off" }, { "gpon.u_t.fact", "-family.policy" }, END };
	const struct omcid_library *lib = omcid_library_current();
	u32 texts0 = 0, texts1 = 0, n0 = omcid_library_cached(&texts0), n1;
	rv(&a, u0, NULL);
	rv(&b, u1, NULL);
	n1 = omcid_library_cached(&texts1);
	expect(a.lib == lib && b.lib == lib && a.prof.base == b.prof.base && n0 == n1 && texts0 == texts1,
	       "persona resolve R0: the owner's rows never reach the library — the same library, the same cache, the same device "
	       "entry with and without them");
	expect(b.prof.nanswer == 2 && b.prof.nattr == 1 && b.prof.ncls == 1 && b.prof.policy.slot[OMCID_POL_UNKNOWN_CLASS] == OMCID_UC_4 &&
	       !(b.prof.policy.behaviours & OMCID_PQ_CP_TYPE_ANY) && !a.prof.nanswer && (a.prof.policy.behaviours & OMCID_PQ_CP_TYPE_ANY) &&
	       !str_eq(a.prof.key, b.prof.key) && !str_eq(a.prof.model_key, b.prof.model_key) &&
	       str_eq(a.prof.base_key, b.prof.base_key),
	       "persona resolve R0: the rows are in the configuration's own profile (the parsed rows, the quirks in force, the keys); "
	       "the base's key is the library entry's");
	omcid_cfg_copy(&c, &b);
	expect(!memcmp(&c.prof, &b.prof, sizeof c.prof) && c.prof.base == b.prof.base && str_eq(c.prof.key, b.prof.key) &&
	       str_eq(c.prof_rows[OMNG_PROW_ANSWER], "257.get=6 65300.set.3=0") && sizeof(struct omcid_profile) < 8192u,
	       "persona resolve R0: the profile is a fixed-size part of struct omcid_cfg, copied with it");
}
OMCID_UTEST(t_persona_resolve_r0);

/* ================================================================================================ R1 */
static void t_persona_resolve_r1(void)
{
	static struct omcid_cfg c;
	static const struct rkv by_id[] = { ID("TEST", "DEVMODEL-X"), END };
	static const struct rkv named[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.persona", "du" }, END };
	static const struct rkv generic[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.persona", "generic" }, END };
	static const struct rkv autow[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.persona", "auto" }, END };
	static const struct rkv nomatch[] = { ID("TEST", "OTHER"), END };
	static const struct rkv lacks[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.persona", "fgw6" }, { "gpon.onu.ont_version", "KEEP" }, END };
	/* THE CUSTOM PROFILE the option names — its base chooses (by name, generic, auto), a name no section has
	 * is refused and named (the automatic choice), a base the section's validator refuses too (its cells stay in force) */ /*@ W1334 §5.6 (part O2) */
	static const struct rkv prof_named[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.persona", "u_mine" }, { "gpon.u_mine", "profile" },
						 { "gpon.u_mine.base", "du" }, { "gpon.u_mine.cell", "256.4=1" }, END };
	static const struct rkv prof_auto[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.persona", "u_mine" }, { "gpon.u_mine", "profile" },
						{ "gpon.u_mine.cell", "256.4=1" }, END };
	static const struct rkv prof_generic[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.persona", "u_mine" }, { "gpon.u_mine", "profile" },
						   { "gpon.u_mine.base", "generic" }, END };
	static const struct rkv prof_none[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.persona", "u_gone" }, { "gpon.onu.ont_version", "KEEP" },
						{ "gpon.u_other", "profile" }, { "gpon.u_other.cell", "256.4=1" }, END };
	static const struct rkv prof_typed[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.persona", "u_mine" }, { "gpon.u_mine", "interface" },
						 { "gpon.u_mine.cell", "256.4=1" }, END };
	static const struct rkv prof_badbase[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.persona", "u_mine" }, { "gpon.u_mine", "profile" },
						   { "gpon.u_mine.base", "u_other" }, { "gpon.u_mine.cell", "256.4=1" }, END };
	if (!small_use())
		return;
	rv(&c, by_id, NULL);
	expect(c.prof.base && str_eq(c.prof.base->name, "dv") && c.prof.base_by == OMCID_BASE_IDENTITY && c.prof.matched == c.prof.base &&
	       c.prof.idmatch == 1, "persona resolve R1: empty -> the automatic device the identity names");
	rv(&c, autow, NULL);
	expect(c.prof.base && str_eq(c.prof.base->name, "dv") && c.prof.base_by == OMCID_BASE_IDENTITY,
	       "persona resolve R1: auto is the automatic choice");
	rv(&c, named, NULL);
	expect(c.prof.base && str_eq(c.prof.base->name, "du") && c.prof.base_by == OMCID_BASE_OWNER && c.prof.matched &&
	       str_eq(c.prof.matched->name, "dv") && c.prof.idmatch == -1,
	       "persona resolve R1: a device's name -> that device, whatever the identity names");   /* (du names no identity) */
	rv(&c, generic, NULL);
	expect(!c.prof.base && c.prof.generic && c.prof.base_by == OMCID_BASE_OWNER, "persona resolve R1: generic -> no device");
	rv(&c, nomatch, NULL);
	expect(!c.prof.base && c.prof.base_by == OMCID_BASE_NONE && !c.prof.matched, "persona resolve R1: an identity no device "
	       "names -> none");
	rv(&c, lacks, NULL);
	expect(c.prof.base_bad && c.prof.base && str_eq(c.prof.base->name, "dv") && c.prof.base_by == OMCID_BASE_IDENTITY &&
	       c.id.version_set && !memcmp(c.id.version, "KEEP", 4) && c.prof.base_why == OMCID_BB_NAME,
	       "persona resolve R1: a name the library lacks is refused and named; the automatic choice runs and no other value is lost");
	rv(&c, prof_named, NULL);
	expect(c.prof.profile && !c.prof.base_bad && c.prof.base && str_eq(c.prof.base->name, "du") &&
	       c.prof.base_by == OMCID_BASE_OWNER && c.id.tm == 1 && omcid_prof_from(&c.prof, "tm_option") == OMCID_BY_PROFILE,
	       "persona resolve R1 (W1334 §5.6): a custom profile's name -> its section's base by name, its cells in force");
	rv(&c, prof_auto, NULL);
	expect(c.prof.profile && !c.prof.base_bad && c.prof.base && str_eq(c.prof.base->name, "dv") &&
	       c.prof.base_by == OMCID_BASE_IDENTITY && c.id.tm == 1 && omcid_prof_from(&c.prof, "tm_option") == OMCID_BY_PROFILE,
	       "persona resolve R1 (W1334 §5.6): a custom profile with no base follows the model the identity chooses (auto) — its "
	       "cell over that model's");
	rv(&c, prof_generic, NULL);
	expect(c.prof.profile && !c.prof.base && c.prof.generic && c.prof.base_by == OMCID_BASE_OWNER,
	       "persona resolve R1 (W1334 §5.6): a custom profile on generic: no model");
	rv(&c, prof_none, NULL);
	expect(c.prof.base_bad && c.prof.base_why == OMCID_BB_SECTION && !c.prof.profile && c.prof.base &&
	       str_eq(c.prof.base->name, "dv") && c.prof.base_by == OMCID_BASE_IDENTITY && c.id.tm == 2 &&
	       omcid_prof_from(&c.prof, "tm_option") == OMCID_BY_MODEL && c.id.version_set && !memcmp(c.id.version, "KEEP", 4),
	       "persona resolve R1 (W1334 §5.6): a custom profile's name no section has is refused and named — the model the identity "
	       "chooses, no other section's cells, the unit's values kept");   /* profile-mutant: section_found */
	rv(&c, prof_typed, NULL);
	expect(c.prof.base_bad && c.prof.base_why == OMCID_BB_SECTION && !c.prof.profile && c.id.tm == 2,
	       "persona resolve R1 (W1334 §5.6): a section of that name that is no `profile` is none");
	rv(&c, prof_badbase, NULL);
	expect(c.prof.base_bad && c.prof.base_why == OMCID_BB_PROFILE_BASE && c.prof.profile && c.prof.base &&
	       str_eq(c.prof.base->name, "dv") && c.prof.base_by == OMCID_BASE_IDENTITY && c.id.tm == 1,
	       "persona resolve R1 (W1334 §5.6): a custom profile's base the validator refuses (another profile) is named; the model "
	       "the identity chooses, the profile's cells kept in force");
	small_end();
}
OMCID_UTEST(t_persona_resolve_r1);

/* ================================================================================================ R2 */
static void t_persona_resolve_r2(void)
{
	static struct omcid_cfg c;
	static const struct rkv dev[] = { ID("TEST", "DEVMODEL"), END };
	static const struct rkv nodev[] = { ID("TEST", "OTHER"), END };
	static const struct rkv du[] = { { "gpon.onu.persona", "du" }, END };
	if (!small_use())
		return;
	rv(&c, dev, SN_SX);
	expect(c.prof.family && str_eq(c.prof.family->name, "sx") && c.prof.family_by == OMCID_FAM_MODEL &&
	       str_eq(c.serial_prefix, "SXSX"),
	       "persona resolve R2: a family is never the owner's choice (W1334 §5.5): the base's own family stands, the serial "
	       "naming it too gives no other");
	rv(&c, dev, SN_SY);
	expect(c.prof.family && str_eq(c.prof.family->name, "sx") && c.prof.family_by == OMCID_FAM_MODEL && str_eq(c.serial_prefix, "SYSY"),
	       "persona resolve R2: then the base's own stack (over the serial's maker code)");
	rv(&c, nodev, SN_SY);
	expect(c.prof.family && str_eq(c.prof.family->name, "sy") && c.prof.family_by == OMCID_FAM_SERIAL,
	       "persona resolve R2: then the stack of the serial's maker code");
	rv(&c, du, SN_SY);
	expect(c.prof.base && !c.prof.base->family_name && c.prof.family && str_eq(c.prof.family->name, "sy") &&
	       c.prof.family_by == OMCID_FAM_SERIAL, "persona resolve R2: a base that names no stack leaves it to the serial");
	rv(&c, nodev, NULL);
	expect(!c.prof.family && c.prof.family_by == OMCID_FAM_NONE, "persona resolve R2: no serial known -> no stack");
	rv(&c, nodev, SN_SX);
	expect(c.prof.family && str_eq(c.prof.family->name, "sx") && c.prof.family_by == OMCID_FAM_SERIAL && c.prof.nlayer == 1 &&
	       c.prof.layer[0].doc == c.prof.family && !c.prof.layer[0].consent,
	       "persona resolve R2: with no device the family is the one layer — the serial's — and never the owner's pick");
	rv(&c, dev, SN_SY);
	expect(c.prof.family && str_eq(c.prof.family->name, "sx") && c.prof.family_by == OMCID_FAM_MODEL && c.prof.nlayer == 2 &&
	       c.prof.layer[0].doc == c.prof.base && c.prof.layer[1].doc == c.prof.family && !c.prof.layer[1].consent,
	       "persona resolve R2: the layers are the model, then its family (the family's statements never consented to)");
	small_end();
}
OMCID_UTEST(t_persona_resolve_r2);

/* ================================================================================================ R3 */
static void t_persona_resolve_r3(void)
{
	static struct omcid_cfg c;
	/* the base alone (chosen by name, nothing typed) */
	static const struct rkv base[] = { { "gpon.onu.persona", "dv" }, END };
	/* the owner over the base, field by field */
	static const struct rkv own[] = { { "gpon.onu.persona", "u_r3" }, { "gpon.u_r3", "profile" }, { "gpon.u_r3.base", "dv" },
					  { "gpon.u_r3.cell", "256.4=0" }, ID("OWNR", "OWNEQUIP"), { "gpon.onu.ont_version", "OV9" },
					  { "gpon.onu.omcid_version", "OSW0" }, { "gpon.onu.omcid_version2", "OSW1" },
					  { "gpon.onu.omcc_version", "162" }, { "gpon.onu.ident_pad", "nul" }, { "gpon.u_r3.policy", "card_identity=0 iop_mask=9 unsupported=refuse dying_gasp=on" }, END };
	/* owner's values the fields refuse: each falls to the base's */
	static const struct rkv refused[] = { { "gpon.onu.persona", "u_r3" }, { "gpon.u_r3", "profile" }, { "gpon.u_r3.base", "dv" },
					      { "gpon.u_r3.cell", "256.4=7" }, ID("TOOLONG", "AN-EQUIPMENT-ID-OF-MORE-THAN-20"),
					      { "gpon.onu.omcid_version", "\\0X" }, { "gpon.onu.omcc_version", "999" }, { "gpon.u_r3.policy", "card_identity=maybe iop_mask=0x unsupported=lenient dying_gasp=yes" }, END };
	/*@ an owner's text with its own trailing 0x00 padding under the model's space padding: the zeros are dropped, then blanks
	 * (a rule's pad(ident(...)) — ident_pad_space; W1334 part O5c moved its mutant here from the matrix, which has no model) */
	static const struct rkv own_pad0[] = { { "gpon.onu.persona", "dv" }, ID("TEST", "OWNEQUIP\\0\\0"), { "gpon.onu.ont_version", "OV9\\0" },
					       END };
	static const struct rkv none[] = { ID("TEST", "OTHER"), END };
	static const struct rkv typed_sw[] = { { "gpon.onu.omcid_version", "V5R019" }, END };
	static const struct rkv sw1_only[] = { { "gpon.onu.persona", "dv" }, { "gpon.onu.omcid_version", "OSW0" }, END };
	static const struct rkv cc4[] = { { "gpon.onu.persona", "dv" }, { "gpon.onu.ont_version", "CC4.A" }, END };
	static const struct rkv stk_omcc[] = { ID("TEST", "OTHER"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.fact", "+family.omcc" }, END };
	if (!small_use())
		return;

	rv(&c, base, NULL);
	expect(c.id.vendor_src == OMCID_ID_CONFIG && !memcmp(c.id.vendor, "TEST", 4) && omcid_prof_from(&c.prof, "vendor_id") == OMCID_BY_MODEL &&
	       c.id.equip_pad && !memcmp(c.id.equip, "DEVMODEL            ", 20) && omcid_prof_from(&c.prof, "equipment_id") == OMCID_BY_MODEL &&
	       c.id.version_set && !memcmp(c.id.version, "DV1           ", 14) && omcid_prof_from(&c.prof, "ont_version") == OMCID_BY_MODEL,
	       "persona resolve R3 label: a pinned base with empty identity options presents the base's samples (vendor id, "
	       "equipment id, ONT version — padded by the base's own ident_pad)");
	expect(c.id.sw_set[0] && !memcmp(c.id.sw[0], "SW-A          ", 14) && c.id.sw_set[1] && !memcmp(c.id.sw[1], "SW-B          ", 14) &&
	       omcid_prof_from(&c.prof, "sw_version_0") == OMCID_BY_MODEL && omcid_prof_from(&c.prof, "sw_version_1") == OMCID_BY_MODEL,
	       "persona resolve R3 label: ... and the base's software versions on ME 7's two instances");
	expect(c.id.omcc == 150 && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_MODEL && has_word(&c, "-o", "160") && c.id.tm == 2 &&
	       omcid_prof_from(&c.prof, "tm_option") == OMCID_BY_MODEL && c.id.pad_space && omcid_prof_from(&c.prof, "ident_pad") == OMCID_BY_MODEL &&
	       c.id.card_word == OMCID_ME6_VERSION && omcid_prof_from(&c.prof, "card_identity") == OMCID_BY_MODEL && t_card(&c.id, 6, 4) &&
	       !memcmp(t_card(&c.id, 6, 4), c.id.version, 14) && has_word(&c, "-i", "5") && omcid_prof_from(&c.prof, "iop_mask") == OMCID_BY_MODEL &&
	       c.iop_src == OMCID_SRC_PERSONA,
	       "persona resolve R3 model: the base's OMCC version (presented; omcid runs 160), TM option, padding, card identity "
	       "(every circuit pack: the ONT version as ONU-G presents it — W1446 IDR) and IOP mask (the one omcid runs)");
	expect(c.prof.unsupported == OMCID_UNSUP_DEFAULT && c.prof.unsupported_from == OMCID_BY_MODULE && !c.prof.dying_gasp &&
	       c.prof.dying_gasp_by == OMCID_BY_MODEL,
	       "persona resolve R3 model: the answer rule the module's (the base states none), the Dying Gasp rule the base's");

	rv(&c, own_pad0, NULL);
	expect(c.id.equip_pad && !memcmp(c.id.equip, "OWNEQUIP            ", 20) && c.id.version_set &&
	       !memcmp(c.id.version, "OV9           ", 14) && omcid_prof_from(&c.prof, "equipment_id") == OMCID_BY_UNIT,
	       "persona resolve R3 label: an owner's text ending in its own \\0 padding, under the model's space padding: the zeros "
	       "dropped, the field filled with blanks");
	rv(&c, own, NULL);
	expect(!memcmp(c.id.vendor, "OWNR", 4) && omcid_prof_from(&c.prof, "vendor_id") == OMCID_BY_UNIT && c.id.equip_pad &&
	       !memcmp(c.id.equip, "OWNEQUIP            ", 20) && omcid_prof_from(&c.prof, "equipment_id") == OMCID_BY_UNIT &&
	       !memcmp(c.id.version, "OV9           ", 14) && omcid_prof_from(&c.prof, "ont_version") == OMCID_BY_UNIT &&
	       !memcmp(c.id.sw[0], "OSW0          ", 14) && !memcmp(c.id.sw[1], "OSW1          ", 14) &&
	       omcid_prof_from(&c.prof, "sw_version_0") == OMCID_BY_UNIT && omcid_prof_from(&c.prof, "sw_version_1") == OMCID_BY_UNIT,
	       "persona resolve R3 label: the unit's option comes before the base's sample, field by field — what the owner's text "
	       "leaves unfilled is filled with the MODEL's padding (W1334 §5.6: gpon.onu.ident_pad is read no more)");
	expect(c.id.omcc == -1 && has_word(&c, "-o", "162") && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_UNIT && c.id.tm == 0 &&
	       omcid_prof_from(&c.prof, "tm_option") == OMCID_BY_PROFILE && c.id.pad_space && omcid_prof_from(&c.prof, "ident_pad") == OMCID_BY_MODEL &&
	       c.id.card_word == OMCID_ME6_OFF && !t_card(&c.id, 6, 4) && omcid_prof_from(&c.prof, "card_identity") == OMCID_BY_PROFILE &&
	       has_word(&c, "-i", "9") && omcid_prof_from(&c.prof, "iop_mask") == OMCID_BY_PROFILE && c.iop_src == OMCID_SRC_UCI,
	       "persona resolve R3 model: the unit's OMCC version, the custom profile's TM option, card identity 0 (a valid 0 is the "
	       "owner's value, over the base's 1) and IOP mask (its `list policy` items) come before the base's; the padding is the "
	       "base's");
	expect(c.prof.unsupported == OMCID_UNSUP_REFUSE && c.prof.unsupported_from == OMCID_BY_PROFILE && c.prof.dying_gasp &&
	       c.prof.dying_gasp_by == OMCID_BY_PROFILE,
	       "persona resolve R3 model: the custom profile's answer rule and Dying Gasp rule come before the base's");

	rv(&c, refused, NULL);
	expect(c.prof.label_bad[OMCID_PL_VENDOR] && !memcmp(c.id.vendor, "TEST", 4) && omcid_prof_from(&c.prof, "vendor_id") == OMCID_BY_MODEL &&
	       c.prof.label_bad[OMCID_PL_SW0] && !memcmp(c.id.sw[0], "SW-A", 4) && omcid_prof_from(&c.prof, "sw_version_0") == OMCID_BY_MODEL &&
	       c.omcc_bad && c.id.omcc == 150 && c.id.tm == 2 && c.prof.cells.n == 1 && c.prof.cells.state[0] == OMCID_CS_REFUSED &&
	       c.id.pad_space && c.id.card_word == OMCID_ME6_VERSION &&
	       c.prof.rows[OMNG_PROW_POLICY].n == 4 && c.prof.rows[OMNG_PROW_POLICY].state[0] == OMCID_CS_REFUSED &&
	       c.prof.rows[OMNG_PROW_POLICY].state[1] == OMCID_CS_REFUSED && c.prof.rows[OMNG_PROW_POLICY].state[2] == OMCID_CS_REFUSED &&
	       c.prof.rows[OMNG_PROW_POLICY].state[3] == OMCID_CS_REFUSED &&
	       has_word(&c, "-i", "5") && c.prof.unsupported == OMCID_UNSUP_DEFAULT && !c.prof.dying_gasp &&
	       c.prof.dying_gasp_by == OMCID_BY_MODEL,
	       "persona resolve R3: a refused owner's value is named and the next layer applies — the base's, for every field");

	rv(&c, none, NULL);
	expect(c.id.vendor_src == OMCID_ID_CONFIG && omcid_prof_from(&c.prof, "vendor_id") == OMCID_BY_UNIT && !c.id.version_set &&
	       omcid_prof_from(&c.prof, "ont_version") == OMCID_BY_MODULE && !c.id.sw_set[0] && c.id.omcc == -1 && c.id.tm == -1 &&
	       !c.id.pad_space && c.id.card_word == OMCID_ME6_OFF && has_word(&c, "-i", "0") && c.prof.dying_gasp &&
	       c.prof.dying_gasp_by == OMCID_BY_MODULE && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_MODULE,
	       "persona resolve R3: with no base and no stack every value the owner does not give is the module's own");
	rv(&c, typed_sw, NULL);
	expect(c.id.sw_set[0] && c.id.sw_set[1] && !memcmp(c.id.sw[1], "V5R019\0", 7) && omcid_prof_from(&c.prof, "sw_version_1") == OMCID_BY_UNIT,
	       "persona resolve R3 label: a typed software version applies (no switch beside it), on both images");
	rv(&c, sw1_only, NULL);
	expect(!memcmp(c.id.sw[0], "OSW0", 4) && !memcmp(c.id.sw[1], "OSW0", 4) && omcid_prof_from(&c.prof, "sw_version_1") == OMCID_BY_UNIT,
	       "persona resolve R3 label: the owner's image-0 version is image 1's too unless image 1 has its own (over the "
	       "base's second sample)");
	rv(&c, cc4, NULL);
	expect(c.id.card_word == OMCID_ME6_VERSION && !t_card(&c.id, 6, 4) && !memcmp(c.id.version, "CC4.A", 5),
	       "persona resolve R3 card identity: mode 1 leaves the circuit packs alone when the ONT version in force is the text "
	       "CC4.A");
	/* the stack layer: its OMCC version where neither the owner nor the base gives one */
	rv(&c, none, SN_SY);
	expect(c.id.omcc == 129 && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_FAMILY, "persona resolve R3: then the stack's (its OMCC "
	       "version of evidence maker)");
	rv(&c, none, SN_SX);
	expect(c.id.omcc == -1 && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_MODULE, "persona resolve R3 / R6: a stack's provisional "
	       "OMCC version is held back: the module's");
	rv(&c, stk_omcc, SN_SX);
	expect(c.id.omcc == 133 && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_FAMILY && c.prof.rows[OMNG_PROW_SWITCH].state[0] == OMCID_CS_APPLIED,
	       "persona resolve R3 / R6: ... applied by the custom profile's switch +family.omcc");
	small_end();
}
OMCID_UTEST(t_persona_resolve_r3);

/* ======================================================= THE LABEL CELLS' BYTES ARE THE ONES THE OLT READS
 * The small library's dv states the padding `space`. Under it persona.json's label cells carry, in each half (model / owner /
 * in force), the label's bytes AS LAID FOR THE OLT — the engine's one rule (omcid_config.c omcid_cfg_label_lay) — and `same`
 * compares those bytes: the model alone; the owner's text unpadded; with its own trailing blanks; with its own trailing \0;
 * another text. Every in-force hex is checked against the OLT's own Get of the attribute (ONU-G 256.1 / 256.2, ONU2-G 257.1,
 * ME 7 7.0.1) over the MIB the daemon builds with that identity, and an owner's hex against the in-force one where his value
 * is in force. Synthetic values only */ /*@ W1334 part O9b */
static char g_ll_doc[1u << 17];
static const char *ll_doc(const struct omcid_cfg *c)
{
	struct omcid_rbjson j;
	struct omcid_opts o;
	strbuf sb;
	char *av[OMCID_CFG_ARGV_MAX + 1];
	av[0] = (char *)"omcid";
	for (int i = 0; i < c->argc; i++)
		av[i + 1] = (char *)c->argv[i];
	(void)omcid_opts_parse(&o, c->argc + 1, av, NULL);
	sb_init(&sb, g_ll_doc, sizeof g_ll_doc);
	sb_putc(&sb, '{');
	omcid_profile_render(omcid_rbjson_init(&j, &sb, false), c, &o);
	sb_putc(&sb, '}');
	return sb_ok(&sb) ? g_ll_doc : NULL;
}
/* cells[id].half's hex (half "model" / "owner" / "in_force") into hex: "null" for a null hex or half, "?" for no such row */
static void ll_hex(const char *doc, const char *id, const char *half, char *hex, size_t cap)
{
	struct jv d, x, e, y;
	char rid[24], path[16], k[24];
	strlcpy(hex, "?", cap);
	if (!doc)
		return;
	d = jv_at(doc, doc + strlen(doc));
	if (!jv_get(d, "persona.cells", &x))
		return;
	for (u32 i = 0;; i++) {
		snprintf(path, sizeof path, "%u", (unsigned)i);
		if (!jv_get(x, path, &e))
			return;
		if (!jv_get(e, "id", &y) || !jv_str(y, rid, sizeof rid) || !str_eq(rid, id))
			continue;
		snprintf(k, sizeof k, "%s.hex", half);
		if (!jv_get(e, k, &y) || jv_is_null(y))
			strlcpy(hex, "null", cap);
		else if (!jv_str(y, hex, cap))
			strlcpy(hex, "?", cap);
		return;
	}
}
/* cells[id].same: 1 true, 0 false, -1 null, -2 no row */
static int ll_same(const char *doc, const char *id)
{
	struct jv d, x, e, y;
	char rid[24], path[16];
	bool b;
	d = jv_at(doc, doc + strlen(doc));
	if (!doc || !jv_get(d, "persona.cells", &x))
		return -2;
	for (u32 i = 0;; i++) {
		snprintf(path, sizeof path, "%u", (unsigned)i);
		if (!jv_get(x, path, &e))
			return -2;
		if (!jv_get(e, "id", &y) || !jv_str(y, rid, sizeof rid) || !str_eq(rid, id))
			continue;
		if (!jv_get(e, "same", &y) || jv_is_null(y))
			return -1;
		return jv_bool(y, &b) ? (int)b : -2;
	}
}
/* the OLT's Get of attribute mask m (one attribute, n bytes) of cls / inst, as hex into out; "" = no answer */
static void ll_get(u16 cls, u16 inst, u16 m, u32 n, char *out)
{
	static u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u8 b[2];
	out[0] = 0;
	set_be16(b, m);
	static u16 tci = 0x7900;
	if (xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), tci++, OMCI_ACT_GET, cls, inst, b, 2, rsp, &r) != 0 ||
	    r.content_len < 3u + n || r.content[0] != OMCI_MR_OK)
		return;
	for (u32 i = 0; i < n; i++)
		snprintf(out + 2u * i, 3, "%02x", r.content[3 + i]);
}
#define LL_EQ "4445564d4f44454c202020202020202020202020"    /* DEVMODEL and 12 blanks */
#define LL_VER "4456312020202020202020202020"                /* DV1 and 11 blanks */
/* the document's member at path (a text) equals want */
static bool ll_str(const char *doc, const char *path, const char *want)
{
	struct jv d, y;
	char t[32];
	if (!doc)
		return false;
	d = jv_at(doc, doc + strlen(doc));
	return jv_get(d, path, &y) && jv_str(y, t, sizeof t) && str_eq(t, want);
}

/* a named check of case `name` (SAY the values on a failure) */
static char g_ll_say[256];
static const char *ll_say(const char *in, const char *get, const char *model, const char *owner, int same)
{
	snprintf(g_ll_say, sizeof g_ll_say, "in force %s, the Get %s, the model's %s, the owner's %s, same %d", in, get, model, owner, same);
	return g_ll_say;
}
static void ll_expect(int cond, const char *name, const char *what, const char *vals)
{
	char t[320];
	snprintf(t, sizeof t, "persona resolve label laid: %s — %s", name, what);
	expect(cond, t);
	if (!cond && vals[0])
		SAY("  %s\n", vals);
}
static void t_persona_resolve_label_laid(void)
{
	static struct omcid_cfg c;
	static const struct { const char *name, *equip, *version, *vendor; int same_eq, same_ver; const char *want_eq, *want_ver; } K[] = {
		/* the model alone: its texts laid (DEVMODEL, DV1 — blanks to the field), no owner, no comparison */
		{ "the model alone", NULL, NULL, NULL, -1, -1, LL_EQ, LL_VER },
		/* the owner's texts equal to the model's, typed unpadded: laid as the model's, `same` */
		{ "typed unpadded", "DEVMODEL", "DV1", NULL, 1, 1, LL_EQ, LL_VER },
		/*@ ... typed with blanks of their own (\x20: a blank at either end of an option is never part of its value, W1036): the
		 * same bytes the OLT reads, `same` (a comparison of the texts says otherwise) */
		{ "typed with its own blanks", "DEVMODEL\\x20\\x20\\x20\\x20", "DV1\\x20\\x20", NULL, 1, 1, LL_EQ, LL_VER },
		/* ... typed with its own trailing \0: dropped, then the model's blanks — `same` */
		{ "typed with its own \\0", "DEVMODEL\\0\\0", "DV1\\0", NULL, 1, 1, LL_EQ, LL_VER },
		/* another text: his, laid — not `same`; a vendor id shorter than its 4 bytes: 0x00-filled (ONU-G 256.1 has no space form) */
		{ "another text", "OWNEQ", "OV9", "TE", 0, 0, "4f574e4551202020202020202020202020202020", "4f56392020202020202020202020" },
	};
	if (!small_use())
		return;
	for (u32 k = 0; k < ARRAY_LEN(K); k++) {
		struct rkv u[6] = { { "gpon.onu.persona", "dv" } };
		u32 n = 1;
		char mh[64], oh[64], ih[64], g[64];
		const char *doc;
		if (K[k].equip)
			u[n++] = (struct rkv){ "gpon.onu.equipment_id", K[k].equip };
		if (K[k].version)
			u[n++] = (struct rkv){ "gpon.onu.ont_version", K[k].version };
		if (K[k].vendor)
			u[n++] = (struct rkv){ "gpon.onu.vendor_id", K[k].vendor };
		u[n] = (struct rkv)END;
		rv(&c, u, NULL);
		doc = ll_doc(&c);
		omcid_profile_set(&c.prof);
		omcid_ident_set(&c.id);
		if (!doc || !c.id.pad_space || !omcid_test_cli_env_omcc("mibs/data_1v_8q.ini", 160u)) {
			ll_expect(false, K[k].name, "the document renders, the padding in force is space, the MIB builds", "");
			omcid_ident_set(NULL);
			continue;
		}
		(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
		ll_expect(ll_str(doc, "persona.base.ident_pad", "space"), K[k].name,
			  "persona.base.ident_pad says the padding the label texts are laid with: space (the model's)", "");
		if (K[k].equip && strstr(K[k].equip, "\\x20"))   /* (the case's own blanks reach the owner's half: else it measures nothing) */
			ll_expect(strstr(doc, "\"value\":\"DEVMODEL\\\\x20\\\\x20\\\\x20\\\\x20\"") != NULL, K[k].name,
				  "the owner's text keeps its own blanks (the case is not vacuous)", "");
		/* the equipment id (ONU2-G 257.1, 20 bytes) */
		ll_hex(doc, "equipment_id", "model", mh, sizeof mh);
		ll_hex(doc, "equipment_id", "owner", oh, sizeof oh);
		ll_hex(doc, "equipment_id", "in_force", ih, sizeof ih);
		ll_get(257, 0, 0x8000, 20, g);
		ll_expect(str_eq(ih, g) && str_eq(ih, K[k].want_eq) && str_eq(mh, LL_EQ) &&
		       (K[k].equip ? str_eq(oh, ih) : str_eq(oh, "null")) && ll_same(doc, "equipment_id") == K[k].same_eq,
		       K[k].name, "the equipment id's cells carry the bytes the OLT's Get of ONU2-G 257.1 reads, and `same` compares "
		       "them", ll_say(ih, g, mh, oh, ll_same(doc, "equipment_id")));
		/* the ONT version (ONU-G 256.2, 14 bytes) */
		ll_hex(doc, "ont_version", "model", mh, sizeof mh);
		ll_hex(doc, "ont_version", "owner", oh, sizeof oh);
		ll_hex(doc, "ont_version", "in_force", ih, sizeof ih);
		ll_get(256, 0, 0x4000, 14, g);
		ll_expect(str_eq(ih, g) && str_eq(ih, K[k].want_ver) && str_eq(mh, LL_VER) &&
		       (K[k].version ? str_eq(oh, ih) : str_eq(oh, "null")) && ll_same(doc, "ont_version") == K[k].same_ver,
		       K[k].name, "the ONT version's cells carry the bytes the OLT's Get of ONU-G 256.2 reads, and `same` compares "
		       "them", ll_say(ih, g, mh, oh, ll_same(doc, "ont_version")));
		/* the vendor id (ONU-G 256.1, 4 bytes): never blanks — the model's TEST fills it, the owner's TE is 0x00-filled */
		ll_hex(doc, "vendor_id", "model", mh, sizeof mh);
		ll_hex(doc, "vendor_id", "owner", oh, sizeof oh);
		ll_hex(doc, "vendor_id", "in_force", ih, sizeof ih);
		ll_get(256, 0, 0x8000, 4, g);
		ll_expect(str_eq(ih, g) && str_eq(ih, K[k].vendor ? "54450000" : "54455354") && str_eq(mh, "54455354") &&
		       (K[k].vendor ? str_eq(oh, "54450000") : str_eq(oh, "null")),
		       K[k].name, "the vendor id's cells carry the bytes the OLT's Get of ONU-G 256.1 reads, 0x00-filled under the "
		       "padding space", ll_say(ih, g, mh, oh, -3));
		/* image 0's software version (ME 7 7.0.1, 14 bytes): the model's SW-A, laid */
		ll_hex(doc, "sw_version_0", "model", mh, sizeof mh);
		ll_hex(doc, "sw_version_0", "in_force", ih, sizeof ih);
		ll_get(7, 0, 0x8000, 14, g);
		ll_expect(str_eq(ih, g) && str_eq(ih, "53572d4120202020202020202020") && str_eq(mh, ih),
		       K[k].name, "image 0's version cells carry the bytes the OLT's Get of ME 7 7.0.1 reads",
		       ll_say(ih, g, mh, "-", -3));
		omcid_test_cli_env_end();
		omcid_ident_set(NULL);
	}
	small_end();
}
OMCID_UTEST(t_persona_resolve_label_laid);

/* persona.base.ident_pad on the SHIPPED library — a model stating `nul` (ptin_gs0100gh: its texts 0x00-filled),
 * a model stating none (fgw6), no model at all: always rendered, `nul`; the `space` model is t_persona_resolve_label_laid's */ /*@ W1334 part O9c */
static void t_persona_resolve_pad_member(void)
{
	static struct omcid_cfg c;
	static const struct { const char *persona, *name; } K[] = {
		{ "ptin_gs0100gh", "a model stating nul" }, { "fgw6", "a model stating none" }, { NULL, "no model" } };
	for (u32 k = 0; k < ARRAY_LEN(K); k++) {
		struct rkv u[4] = { ID("TEST", "OTHER"), END, END };
		const char *doc;
		char eq[64];
		if (K[k].persona)
			u[2] = (struct rkv){ "gpon.onu.persona", K[k].persona };
		rv(&c, u, NULL);
		doc = ll_doc(&c);
		ll_hex(doc, "equipment_id", "in_force", eq, sizeof eq);
		ll_expect(doc && (!K[k].persona || (c.prof.base && str_eq(c.prof.base->name, K[k].persona))) && !c.id.pad_space &&
			  ll_str(doc, "persona.base.ident_pad", "nul") && str_eq(eq, "4f54484552" "000000000000000000000000000000"),
			  K[k].name, "persona.base.ident_pad is nul and the equipment id's in-force hex 0x00-filled (pad member)", eq);
	}
}
OMCID_UTEST(t_persona_resolve_pad_member);

/*@ ================================================================================================ W1327: who wins
 * The user's rule (2026-11-16): (1) a value the owner set himself always wins; (2) the profile IN FORCE — chosen by the identity
 * (automatic) or by the owner's gpon.onu.persona — gives the default of a value the owner did not set; (3) else the module's
 * own. Switching between the automatic and a chosen profile, and the library changing underneath (an upgrade), leave the
 * owner's values in force. (That no resolve WRITES an owner's option is structural, not tested here: the resolver reads the
 * configuration through omcid_cfg_io, which has no writer — omcid_config.h.) The profile's software versions come two ways (a
 * label sample, or an ME 7 picture, sw_images): the owner's typed version beats both; the ME 7 level is omcid_test_swdl.c
 * t_persona_precedence_me7. Checks named "persona precedence" (cli_mutants.py rows persona_precedence_*). */
static const char LIBW[] =
	"{'format': 4, 'devices': ["
	"{'name': 'wp', 'label': 'W picture', 'evidence': 'model', 'match': [{'vendor_id': 'WTST', 'equipment_id_prefix': 'WPIC'}], "
	"'label_values': {'ont_version': 'WPV1'}, 'tm_option': 1, 'sw_images': ["
	"{'image': 0, 'version': '5049432d494d4730000000000000', 'committed': 0, 'active': 0, 'valid': 1}, "
	"{'image': 1, 'version': '5049432d494d4731000000000000', 'committed': 1, 'active': 1, 'valid': 1}]}, "
	"{'name': 'ws', 'label': 'W sample', 'evidence': 'model', 'match': [{'vendor_id': 'WTST', 'equipment_id_prefix': 'WSAM'}], "
	"'label_values': {'ont_version': 'WSV1'}, 'sw_images': [{'image': 0, 'version': '4445562d53300000000000000000'}], 'tm_option': 1}"   /* DEV-S0 */
	"]}";
/* the same two devices after an upgrade: every default the library gives moved */
static const char LIBW2[] =
	"{'format': 4, 'devices': ["
	"{'name': 'wp', 'label': 'W picture', 'evidence': 'model', 'match': [{'vendor_id': 'WTST', 'equipment_id_prefix': 'WPIC'}], "
	"'label_values': {'ont_version': 'WPV2'}, 'tm_option': 2, 'sw_images': ["
	"{'image': 0, 'version': '5049432d4e455730000000000000', 'committed': 1, 'active': 1, 'valid': 1}, "
	"{'image': 1, 'version': '5049432d4e455731000000000000', 'committed': 0, 'active': 0, 'valid': 1}]}, "
	"{'name': 'ws', 'label': 'W sample', 'evidence': 'model', 'match': [{'vendor_id': 'WTST', 'equipment_id_prefix': 'WSAM'}], "
	"'label_values': {'ont_version': 'WSV2'}, 'sw_images': [{'image': 0, 'version': '4445562d53390000000000000000'}], 'tm_option': 2}"   /* DEV-S9 */
	"]}";

static bool w_use(const char *lib)
{
	static char t[sizeof LIBW + 64];
	const struct omcid_library *l;
	strlcpy(t, lib, sizeof t);
	for (char *s = t; *s; s++)
		if (*s == '\'')
			*s = '"';
	omcid_test_lib_sweep();
	l = omcid_test_lib_load(t, NULL, NULL, NULL);
	if (!l || !l->loaded) {
		SAY("  persona precedence: the library: %s\n", l ? l->error : "no memory");
		omcid_test_lib_sweep();
		return false;
	}
	return true;
}

/*@ the owner's values in force after a resolve: both software versions OWN-SW0 and the ONT version OWN-OV from THE UNIT, the TM
 * option 0 from THE CUSTOM PROFILE (W1334 §5.6: the owner's two layers), under the model `base` that came into force `by` */
static bool w_owner_wins(const struct omcid_cfg *c, const char *base, u8 by)
{
	return c->prof.base && str_eq(c->prof.base->name, base) && c->prof.base_by == by && c->id.sw_set[0] && c->id.sw_set[1] &&
	       !memcmp(c->id.sw[0], "OWN-SW0\0", 8) && !memcmp(c->id.sw[1], "OWN-SW0\0", 8) &&
	       omcid_prof_from(&c->prof, "sw_version_0") == OMCID_BY_UNIT && omcid_prof_from(&c->prof, "sw_version_1") == OMCID_BY_UNIT && c->id.tm == 0 &&
	       omcid_prof_from(&c->prof, "tm_option") == OMCID_BY_PROFILE && !memcmp(c->id.version, "OWN-OV\0", 7) &&
	       omcid_prof_from(&c->prof, "ont_version") == OMCID_BY_UNIT;
}

static void t_persona_resolve_owner_wins(void)
{
	static struct omcid_cfg c;
	/* the unit's options and the custom profile u_w the persona option names, its cell 256.4 = 0 */ /*@ W1334 §5.6 (part O2) */
#define OWNV { "gpon.onu.omcid_version", "OWN-SW0" }, { "gpon.onu.ont_version", "OWN-OV" }, { "gpon.onu.persona", "u_w" }, \
	     { "gpon.u_w", "profile" }, { "gpon.u_w.cell", "256.4=0" }
	/* automatic: the identity matches the device (the profile's base auto); chosen: the profile's base names it and the
	 * identity matches nothing */
	static const struct rkv wp_auto_own[] = { ID("WTST", "WPIC-1"), OWNV, END };
	static const struct rkv wp_pick_own[] = { { "gpon.u_w.base", "wp" }, ID("OTHR", "NOMATCH"), OWNV, END };
	static const struct rkv ws_auto_own[] = { ID("WTST", "WSAM-1"), OWNV, END };
	static const struct rkv ws_pick_own[] = { { "gpon.u_w.base", "ws" }, ID("OTHR", "NOMATCH"), OWNV, END };
	static const struct rkv wp_auto[] = { ID("WTST", "WPIC-1"), END };
	static const struct rkv wp_pick[] = { { "gpon.onu.persona", "wp" }, ID("OTHR", "NOMATCH"), END };
	static const struct rkv ws_auto[] = { ID("WTST", "WSAM-1"), END };
	static const struct rkv ws_pick[] = { { "gpon.onu.persona", "ws" }, ID("OTHR", "NOMATCH"), END };
#undef OWNV
	bool same;
	if (!w_use(LIBW))
		return;
	/* (1) over (2), both ways a profile comes into force, both ways it carries a software version */
	rv(&c, wp_auto_own, NULL);
	expect(w_owner_wins(&c, "wp", OMCID_BASE_IDENTITY),
	       "persona precedence: a profile chosen AUTOMATICALLY (its ME 7 picture): the owner's software version (both images), TM "
	       "option and ONT version win over its defaults");
	rv(&c, wp_pick_own, NULL);
	expect(w_owner_wins(&c, "wp", OMCID_BASE_OWNER),
	       "persona precedence: the same profile CHOSEN by the owner: his own values still win over its defaults");
	rv(&c, ws_auto_own, NULL);
	expect(w_owner_wins(&c, "ws", OMCID_BASE_IDENTITY),
	       "persona precedence: a profile chosen automatically (a software version sample): the owner's values win");
	rv(&c, ws_pick_own, NULL);
	expect(w_owner_wins(&c, "ws", OMCID_BASE_OWNER),
	       "persona precedence: the same profile chosen by the owner: the owner's values win");
	/* (2): nothing typed — the profile in force gives the default, whichever way it came */
	rv(&c, wp_auto, NULL);
	expect(c.prof.base_by == OMCID_BASE_IDENTITY && !c.id.sw_set[0] && !c.id.sw_set[1] &&
	       omcid_prof_from(&c.prof, "sw_version_0") == OMCID_BY_MODEL && c.id.tm == 1 && omcid_prof_from(&c.prof, "tm_option") == OMCID_BY_MODEL &&
	       !memcmp(c.id.version, "WPV1\0", 5),
	       "persona precedence: nothing typed, the automatic profile's defaults (its picture presents ME 7, its TM option, its "
	       "ONT version)");
	rv(&c, wp_pick, NULL);
	expect(c.prof.base_by == OMCID_BASE_OWNER && !c.id.sw_set[0] && omcid_prof_from(&c.prof, "sw_version_0") == OMCID_BY_MODEL &&
	       c.id.tm == 1 && !memcmp(c.id.version, "WPV1\0", 5),
	       "persona precedence: nothing typed, the chosen profile's defaults");
	rv(&c, ws_auto, NULL);
	expect(c.id.sw_set[0] && !memcmp(c.id.sw[0], "DEV-S0\0", 7) && !memcmp(c.id.sw[1], "DEV-S0\0", 7) &&
	       omcid_prof_from(&c.prof, "sw_version_0") == OMCID_BY_MODEL && omcid_prof_from(&c.prof, "sw_version_1") == OMCID_BY_MODEL,
	       "persona precedence: nothing typed, the automatic profile's software version sample");
	rv(&c, ws_pick, NULL);
	expect(c.id.sw_set[0] && !memcmp(c.id.sw[0], "DEV-S0\0", 7) && omcid_prof_from(&c.prof, "sw_version_0") == OMCID_BY_MODEL,
	       "persona precedence: nothing typed, the chosen profile's software version sample");
	/* switching automatic -> chosen -> automatic -> chosen and back */
	rv(&c, wp_auto_own, NULL);
	same = w_owner_wins(&c, "wp", OMCID_BASE_IDENTITY);
	rv(&c, wp_pick_own, NULL);
	same = same && w_owner_wins(&c, "wp", OMCID_BASE_OWNER);
	rv(&c, ws_auto_own, NULL);
	same = same && w_owner_wins(&c, "ws", OMCID_BASE_IDENTITY);
	rv(&c, wp_auto_own, NULL);
	same = same && w_owner_wins(&c, "wp", OMCID_BASE_IDENTITY);
	expect(same, "persona precedence: switching between the automatic and a chosen profile, back and forth, the owner's values "
	       "stay in force");
	small_end();
	/* the library changing underneath (an upgrade: every default moved) */
	if (!w_use(LIBW2))
		return;
	rv(&c, wp_auto_own, NULL);
	same = w_owner_wins(&c, "wp", OMCID_BASE_IDENTITY);
	rv(&c, wp_pick_own, NULL);
	same = same && w_owner_wins(&c, "wp", OMCID_BASE_OWNER);
	rv(&c, ws_auto_own, NULL);
	same = same && w_owner_wins(&c, "ws", OMCID_BASE_IDENTITY);
	rv(&c, ws_pick_own, NULL);
	same = same && w_owner_wins(&c, "ws", OMCID_BASE_OWNER);
	expect(same, "persona precedence: after the library changed underneath (an upgrade: every default moved), the owner's values "
	       "still win, automatic and chosen");
	rv(&c, ws_auto, NULL);
	expect(!memcmp(c.id.sw[0], "DEV-S9\0", 7) && c.id.tm == 2 && !memcmp(c.id.version, "WSV2\0", 5) &&
	       omcid_prof_from(&c.prof, "sw_version_0") == OMCID_BY_MODEL,
	       "persona precedence: ... and a value the owner did not set follows the new default");
	rv(&c, wp_pick, NULL);
	expect(c.prof.base && (omcid_persona_picture(c.prof.base) ? 2u : 0u) == 2u && !memcmp(omcid_persona_cell(c.prof.base, 7, 0, 1)->bytes, "PIC-NEW0", 8) &&
	       !c.id.sw_set[0] && c.id.tm == 2,
	       "persona precedence: ... the new picture too, for the chosen profile");
	small_end();
}
OMCID_UTEST(t_persona_resolve_owner_wins);

/* ================================================================================================ THE FIVE LAYERS
 * In force = the unit -> the custom profile -> the model -> the family -> the module: each adjacent pair on a row both state, the
 * walk's order shown by which wins. The unit and the profile state disjoint rows (C1: a profile's common cell is refused by the
 * validator), so their pair is C1 itself: a profile's common cell never presented, the unit's — else the model's — instead */ /*@ W1334 §5.6 */
static void t_persona_resolve_layers(void)
{
	static struct omcid_cfg c;
	static const struct rkv um[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.omcc_version", "162" }, END };
	static const struct rkv pm[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.persona", "u_l" }, { "gpon.u_l", "profile" },
					 { "gpon.u_l.cell", "256.4=1" }, END };
	static const struct rkv mf[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.fact", "+family.omcc" }, END };
	static const struct rkv fm[] = { ID("TEST", "OTHER"), END };
	static const struct rkv c1[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.persona", "u_l" }, { "gpon.u_l", "profile" },
					 { "gpon.u_l.cell", "257.2=133 256.2=PROFV" }, END };
	static const struct rkv c1u[] = { ID("TEST", "DEVMODEL-X"), { "gpon.onu.omcc_version", "162" }, { "gpon.onu.persona", "u_l" },
					  { "gpon.u_l", "profile" }, { "gpon.u_l.cell", "257.2=133" }, END };
	if (!small_use())
		return;
	rv(&c, um, NULL);
	expect(c.id.omcc == -1 && has_word(&c, "-o", "162") && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_UNIT,
	       "persona layers: the unit over the model (the unit's OMCC version 162 over dv's 150)");
	rv(&c, pm, NULL);
	expect(c.id.tm == 1 && omcid_prof_from(&c.prof, "tm_option") == OMCID_BY_PROFILE && c.prof.profile,
	       "persona layers: the custom profile over the model (its 256.4 = 1 over dv's 2)");
	rv(&c, mf, SN_SX);
	expect(c.id.omcc == 150 && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_MODEL && c.prof.family &&
	       str_eq(c.prof.family->name, "sx") && c.prof.rows[OMNG_PROW_SWITCH].state[0] == OMCID_CS_APPLIED,
	       "persona layers: the model over the family (dv's 150 over its family sx's OMCC version, applied by +stack.omcc)");
	rv(&c, fm, SN_SY);
	expect(c.id.omcc == 129 && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_FAMILY,
	       "persona layers: the family over the module (sy's 129, the serial's family, with no model)");
	rv(&c, c1, NULL);
	expect(c.id.omcc == 150 && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_MODEL && c.id.version_set &&
	       !memcmp(c.id.version, "DV1", 3) && omcid_prof_from(&c.prof, "ont_version") == OMCID_BY_MODEL &&
	       c.prof.cells.n == 2 && c.prof.cells.state[0] == OMCID_CS_REFUSED && c.prof.cells.state[1] == OMCID_CS_REFUSED,
	       "persona layers: C1 — a custom profile's common cells (257.2, 256.2) are refused, never presented: the model's");
	rv(&c, c1u, NULL);
	expect(c.id.omcc == -1 && has_word(&c, "-o", "162") && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_UNIT,
	       "persona layers: C1 — beside the unit's own OMCC version the profile's is refused: the unit's");
	/*@ ... and the other half of "kept apart" (the second coder, review D2): the unit layer reads a row's OPTION, the profile layer
	 * a non-common row's item — so no row is stated in both stores only while a cell row has an option exactly when it is common
	 * (profile_fields.h: a profile row has no `uci`). The table the loop walks, row by row (omcid_prof_row_field: the resolver's
	 * own copy of it, which is what a change of the table changes) */
	{
		u32 bad = 0, n = 0;
		const struct profile_field *f;
		for (u32 k = 0; (f = omcid_prof_row_field(k)) != NULL; k++) {
			if (!f->cell)
				continue;
			n++;
			if (f->common != (f->uci != NULL)) {
				SAY("  persona layers: row %s (cell %s): common %d, option %s\n", f->id, f->cell, f->common,
				    f->uci ? f->uci : "none");
				bad++;
			}
		}
		expect(n > 6u && bad == 0, "persona layers: the two stores are kept apart — every common cell row has its unit "
		       "option, no other cell row has one (its home is the custom profile's list cell)");
	}
	small_end();
}
OMCID_UTEST(t_persona_resolve_layers);

/*@ ================================================================================================ THE LEARNED OMCC VERSION (W1462 AO2)
 * The module's own home (gpon.onu.omcc_learned, _for, _was — never the owner's omcc_version) and ONE resolver: the owner's option
 * or his custom profile's switch on the row > the version learned on this line (stamped with the model it was learned under) >
 * the model's cell > the family's. The learned version is presented AND run (-o), persona.cells[] says `line`, omcid.json's
 * omcc_version says source `line` and `learned` {value, for, was, state, why}. Checks named "learned omcc" */
static const char *omcc_doc(struct omcid_cfg *c, char *buf, u32 cap)
{
	strbuf sb;
	struct omcid_rbjson j;
	struct omcid_opts o;
	struct omcid_doc_state st;
	char *argv[OMCID_CFG_ARGV_MAX + 2];
	memset(&o, 0, sizeof o);
	memset(&st, 0, sizeof st);
	st.loaded = -1;
	argv[0] = (char *)"omcid";
	for (int i = 0; i < c->argc; i++)
		argv[i + 1] = (char *)c->argv[i];
	if (omcid_opts_parse(&o, c->argc + 1, argv, NULL))
		return "";
	sb_init(&sb, buf, cap);
	sb_putc(&sb, '{');
	omcid_cfg_render(omcid_rbjson_init(&j, &sb, false), c, &o, &st);
	sb_putc(&sb, '}');
	return sb.overflow ? "" : buf;
}
static const char *doc_str(const char *doc, const char *path)
{
	static char out[4][96];
	static u32 at;
	char *o = out[at++ % 4u];
	struct jv v;
	o[0] = 0;
	if (!jv_get(jv_at(doc, doc + strlen(doc)), path, &v))
		return "";
	if (jv_is_null(v))
		return "null";
	if (!jv_get_str(jv_at(doc, doc + strlen(doc)), path, o, 96)) {
		u32 n = v.n < 95u ? v.n : 95u;
		memcpy(o, v.p, n);
		o[n] = 0;
	}
	return o;
}
static void t_persona_resolve_learned_omcc(void)
{
	static struct omcid_cfg c;
	static char doc[64 * 1024];
	const char *d;
#define LRN(v, f) { "gpon.onu.omcc_learned", v }, { "gpon.onu.omcc_learned_for", f }, { "gpon.onu.omcc_learned_was", "160" }
	static const struct rkv model[] = { ID("TEST", "DEVMODEL-X"), END };
	static const struct rkv learn[] = { ID("TEST", "DEVMODEL-X"), LRN("128", "dv"), END };
	static const struct rkv owner[] = { ID("TEST", "DEVMODEL-X"), LRN("128", "dv"), { "gpon.onu.omcc_version", "162" }, END };
	static const struct rkv other[] = { ID("TEST", "DEVMODEL-X"), LRN("128", "dm"), END };
	static const struct rkv bad[] = { ID("TEST", "DEVMODEL-X"), LRN("999", "dv"), END };
	static const struct rkv prof[] = { ID("TEST", "DEVMODEL-X"), LRN("128", "dv"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" },
					   { "gpon.u_t.fact", "+family.omcc" }, END };
	static const struct rkv fam[] = { ID("TEST", "OTHER"), LRN("128", "-"), END };
	if (!small_use())
		return;
	/* no learned version: the model's 150 presented, 160 run */
	rv(&c, model, NULL);
	d = omcc_doc(&c, doc, sizeof doc);
	expect(c.learn == OMCID_LEARN_NONE && c.id.omcc == 150 && has_word(&c, "-o", "160") &&
	       omcid_prof_from(&c.prof, "omcc") == OMCID_BY_MODEL && str_eq(doc_str(d, "omcc_version.learned"), "null") &&
	       str_eq(doc_str(d, "omcc_version.value"), "160") && str_eq(doc_str(d, "omcc_version.presented"), "150") &&
	       str_eq(doc_str(d, "omcc_version.presented_from"), "model"),
	       "learned omcc: none stored -> the model's 150 presented (omcid.json presented 150 from model), 160 run (value 160), "
	       "learned null");
	/* learned under the model in force: over the model's cell — presented AND run, source line, the evidence line */
	rv(&c, learn, NULL);
	d = omcc_doc(&c, doc, sizeof doc);
	expect(c.learn == OMCID_LEARN_IN_FORCE && c.id.omcc == 128 && has_word(&c, "-o", "128") && c.omcc_src == OMCID_SRC_LINE &&
	       omcid_prof_from(&c.prof, "omcc") == OMCID_BY_LINE && c.prof.omcc_run == 0x80 &&
	       str_eq(doc_str(d, "omcc_version.source"), "line") && str_eq(doc_str(d, "omcc_version.value"), "128") &&
	       str_eq(doc_str(d, "omcc_version.learned.state"), "in_force") && str_eq(doc_str(d, "omcc_version.learned.was"), "160") &&
	       str_eq(doc_str(d, "omcc_version.learned.for"), "dv") && str_eq(doc_str(d, "omcc_version.presented"), "128") &&
	       str_eq(doc_str(d, "omcc_version.presented_from"), "line") &&
	       str_eq(doc_str(d, "omcc_version.learned.why"), "learned on this line: the OLT kept switching the module off at version 160"),
	       "learned omcc: learned under dv -> over the model's 150: 128 presented and run, source line, learned in force + why");
	{   /* persona.cells[]'s row omcc says `line` (the renderer reads the loop's row) */
		strbuf sb;
		struct omcid_rbjson j;
		struct omcid_opts o;
		char *argv[OMCID_CFG_ARGV_MAX + 2];
		bool line = false;
		memset(&o, 0, sizeof o);
		argv[0] = (char *)"omcid";
		for (int i = 0; i < c.argc; i++)
			argv[i + 1] = (char *)c.argv[i];
		(void)omcid_opts_parse(&o, c.argc + 1, argv, NULL);
		sb_init(&sb, doc, sizeof doc);
		sb_putc(&sb, '{');
		omcid_profile_render(omcid_rbjson_init(&j, &sb, false), &c, &o);
		sb_putc(&sb, '}');
		if (!sb.overflow) {
			const char *p = strstr(doc, "\"id\":\"omcc\"");
			const char *q = p ? strstr(p, "\"in_force\"") : NULL;
			line = q && strstr(q, "\"from\":\"line\"") && strstr(q, "\"from\":\"line\"") < strstr(q, "}");
		}
		expect(line, "learned omcc: persona.cells[]'s row omcc in force from `line`");
	}
	/* the owner's option over it, at once */
	rv(&c, owner, NULL);
	d = omcc_doc(&c, doc, sizeof doc);
	expect(c.learn == OMCID_LEARN_OWNER && has_word(&c, "-o", "162") && c.omcc_src == OMCID_SRC_UCI &&
	       omcid_prof_from(&c.prof, "omcc") == OMCID_BY_UNIT && str_eq(doc_str(d, "omcc_version.learned.state"), "owner") &&
	       str_eq(doc_str(d, "omcc_version.presented"), "162") && str_eq(doc_str(d, "omcc_version.presented_from"), "unit"),
	       "learned omcc: the owner's option (162) outranks the learned 128 at once; learned state owner");
	/* the owner's custom profile switching the row (his +family.omcc) over it, at once — no wait for the repair's next run */
	rv(&c, prof, SN_SX);
	expect(c.learn == OMCID_LEARN_OWNER && c.id.omcc == 150 && has_word(&c, "-o", "160") &&
	       omcid_prof_from(&c.prof, "omcc") == OMCID_BY_MODEL,
	       "learned omcc: the owner's custom profile switch on the row (+family.omcc) outranks the learned 128 at once");
	/* stamped for another model: not applied */
	rv(&c, other, NULL);
	d = omcc_doc(&c, doc, sizeof doc);
	expect(c.learn == OMCID_LEARN_OTHER_MODEL && c.id.omcc == 150 && has_word(&c, "-o", "160") &&
	       omcid_prof_from(&c.prof, "omcc") == OMCID_BY_MODEL && str_eq(doc_str(d, "omcc_version.learned.state"), "another_model"),
	       "learned omcc: learned under another model (dm) -> not applied, the model's 150; state another_model");
	/* a value THE validator refuses: never applied, said */
	rv(&c, bad, NULL);
	d = omcc_doc(&c, doc, sizeof doc);
	expect(c.learn == OMCID_LEARN_REFUSED && c.id.omcc == 150 && has_word(&c, "-o", "160") &&
	       str_eq(doc_str(d, "omcc_version.learned.state"), "refused"),
	       "learned omcc: a learned 999 is refused, never applied");
	/* no model in force (the family's version): stamped '-' it is over the family's */
	rv(&c, fam, SN_SY);
	expect(c.learn == OMCID_LEARN_IN_FORCE && c.id.omcc == 128 && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_LINE,
	       "learned omcc: no model (stamp '-') -> over the family's 129");
#undef LRN
	small_end();
}
OMCID_UTEST(t_persona_resolve_learned_omcc);

/*@ ================================================================================================ THE TWO HALVES (W1334 §5.8, W1419 P2, P3 (a))
 * THE ONE WALK KEEPS BOTH HALVES OF EVERY ROW: whoever gives a row, the cell loop keeps the owner's statement (`own`: its store,
 * taken or refused, its bytes), what the layers under him give IN FORCE (`under`: his switches counted — what would apply were
 * his value removed) and THE comparison of the two (`same`, made there once) — and decides what is in force as before. The
 * resolver keeps the policy the layers give before the owner's items and his fact switches as he wrote them. Checks named
 * "persona halves" (cli_mutants.py rows persona_halves_*) */
static bool own_is(const struct omcid_prof_cell *r, u8 store, bool taken, const char *bytes, u8 len)
{
	return r->own.store == store && r->own.taken == taken && r->own.len == len && (!len || !memcmp(r->own.bytes, bytes, len));
}

static void t_persona_resolve_halves(void)
{
	static struct omcid_cfg c;
	const int ven = omcid_prof_row("vendor_id"), ov = omcid_prof_row("ont_version"), om = omcid_prof_row("omcc");
	const int tm = omcid_prof_row("tm_option"), ci = omcid_prof_row("card_identity"), ip = omcid_prof_row("iop_mask");
	/* the owner's vendor id over dv's (TEST), differing and equal */
	static const struct rkv over[] = { { "gpon.onu.persona", "dv" }, { "gpon.onu.vendor_id", "OWNR" }, END };
	static const struct rkv equal[] = { { "gpon.onu.persona", "dv" }, { "gpon.onu.vendor_id", "TEST" }, END };
	/* ... over dv's cell the owner SET ASIDE (-model.vendor_id): under it, what applies without his value — no layer's */
	static const struct rkv aside[] = { { "gpon.onu.persona", "u_h" }, { "gpon.u_h", "profile" }, { "gpon.u_h.base", "dv" },
					    { "gpon.onu.vendor_id", "TEST" }, { "gpon.u_h.fact", "-model.vendor_id" }, END };
	/* the owner's OMCC version 160 over the family sx's HELD 133 (provisional; no model): under it the module's 160 — and with
	 * his +family.omcc the family's 133 (his switch counted) */
	static const struct rkv held[] = { ID("TEST", "OTHER"), { "gpon.onu.omcc_version", "160" }, END };
	static const struct rkv plus[] = { ID("TEST", "OTHER"), { "gpon.onu.omcc_version", "160" }, { "gpon.onu.persona", "u_h" },
					   { "gpon.u_h", "profile" }, { "gpon.u_h.fact", "+family.omcc" }, END };
	/* a refused owner's text (more than 4 characters): kept, refused; dv's in force */
	static const struct rkv refused[] = { { "gpon.onu.persona", "dv" }, { "gpon.onu.vendor_id", "TOOLONG" }, END };
	/* the custom profile's cell and settings over dv's; the policy before and after the owner's items; the switches as written
	 * (+model.fixed_answers changes nothing under a model chosen by name: its held answers apply already) */
	static const struct rkv prof[] = { { "gpon.onu.persona", "u_h" }, { "gpon.u_h", "profile" }, { "gpon.u_h.base", "dv" },
					   { "gpon.u_h.cell", "256.4=2" },
					   { "gpon.u_h.policy", "card_identity=1 iop_mask=9 unknown_class=4 ani_g_test_any_select=off unsupported=refuse dying_gasp=on" },
					   { "gpon.u_h.fact", "+model.fixed_answers +family.known_classes" }, END };
	const struct omcid_prof_cell *r;
	if (!small_use())
		return;

	rv(&c, over, NULL);
	r = &c.prof.cell[ven];
	expect(r->from == OMCID_BY_UNIT && !r->cell && !memcmp(c.id.vendor, "OWNR", 4) && own_is(r, OMCID_BY_UNIT, true, "OWNR", 4) &&
	       r->under && r->under->state == OMCID_CELL_VALUE && !memcmp(r->under->bytes, "TEST", 4) &&
	       r->under_from == OMCID_BY_MODEL && r->same == GK_CMP_DIFFERS,
	       "persona halves: the owner's vendor id over the model's — in force his (from unit, no cell, as before), the walk "
	       "keeps BOTH halves: his statement and, under it, the model's cell; `same` false");
	expect(c.prof.cell[ov].own.store == OMCID_BY_MODULE && c.prof.cell[ov].same == GK_CMP_NONE &&
	       c.prof.cell[ov].from == OMCID_BY_MODEL && c.prof.cell[ov].under == c.prof.cell[ov].cell,
	       "persona halves: ... a row the owner does not state: no owner half, `same` none, in force what is under");
	rv(&c, equal, NULL);
	r = &c.prof.cell[ven];
	expect(r->from == OMCID_BY_UNIT && own_is(r, OMCID_BY_UNIT, true, "TEST", 4) && r->under_from == OMCID_BY_MODEL &&
	       r->same == GK_CMP_SAME, "persona halves: ... his value equal to the model's: `same` true (C3: kept, his)");

	rv(&c, aside, NULL);
	r = &c.prof.cell[ven];
	expect(r->from == OMCID_BY_UNIT && !memcmp(c.id.vendor, "TEST", 4) && own_is(r, OMCID_BY_UNIT, true, "TEST", 4) &&
	       !r->under && r->under_from == OMCID_BY_MODULE && r->same == GK_CMP_DIFFERS &&
	       c.prof.rows[OMNG_PROW_SWITCH].state[0] == OMCID_CS_APPLIED,
	       "persona halves: over a model cell the owner SET ASIDE (-model.vendor_id) — under him what applies were his value "
	       "removed (no layer: the module's), so his value equal to the set-aside cell is NOT `same` (W1419 P3 (a))");

	rv(&c, held, SN_SX);
	r = &c.prof.cell[om];
	expect(!c.prof.base && c.prof.family && r->from == OMCID_BY_UNIT && c.id.omcc == -1 && own_is(r, OMCID_BY_UNIT, true, "\xa0", 1) &&
	       !r->under && r->under_from == OMCID_BY_MODULE && r->same == GK_CMP_SAME,
	       "persona halves: the owner's OMCC version 160 over the family's HELD 133 — under him the module's 160: `same` true");
	rv(&c, plus, SN_SX);
	r = &c.prof.cell[om];
	expect(r->from == OMCID_BY_UNIT && c.id.omcc == -1 && has_word(&c, "-o", "160") && r->under && r->under->state == OMCID_CELL_VALUE &&
	       r->under->bytes[0] == 133 && r->under_from == OMCID_BY_FAMILY && r->same == GK_CMP_DIFFERS,
	       "persona halves: ... with his +family.omcc the family's 133 is what applies under him (his switch counted): `same` false "
	       "— and his 160 still in force (nothing in force moved)");

	rv(&c, held, NULL);
	r = &c.prof.cell[ven];
	expect(!c.prof.base && !c.prof.family && r->from == OMCID_BY_UNIT && own_is(r, OMCID_BY_UNIT, true, "TEST", 4) && !r->under &&
	       r->under_from == OMCID_BY_MODULE && r->same == GK_CMP_DIFFERS,
	       "persona halves: an owner's value over nothing (no model, no family) — under him the module's own, which the "
	       "configuration does not know: `same` false");

	rv(&c, refused, NULL);
	r = &c.prof.cell[ven];
	expect(c.prof.label_bad[OMCID_PL_VENDOR] && r->from == OMCID_BY_MODEL && r->cell == r->under && !memcmp(c.id.vendor, "TEST", 4) &&
	       own_is(r, OMCID_BY_UNIT, false, "", 0) && r->own.src == (u8)ven && r->same == GK_CMP_NONE,
	       "persona halves: a refused owner's text is KEPT as his statement (store unit, refused, no bytes), `same` none — the "
	       "model's value in force, as before");

	rv(&c, prof, NULL);
	r = &c.prof.cell[tm];
	expect(r->from == OMCID_BY_PROFILE && c.id.tm == 2 && own_is(r, OMCID_BY_PROFILE, true, "\x02", 1) && r->own.src == 0 &&
	       r->under && r->under_from == OMCID_BY_MODEL && r->same == GK_CMP_SAME,
	       "persona halves: the custom profile's cell 256.4 = 2 over dv's 2 — its item 0 of `list cell`, the model's cell under "
	       "it, `same` true");
	expect(c.prof.cell[ci].from == OMCID_BY_PROFILE && own_is(&c.prof.cell[ci], OMCID_BY_PROFILE, true, "", 0) &&
	       c.prof.cell[ci].own.src == 0 && c.prof.cell[ci].under_from == OMCID_BY_MODEL && c.prof.cell[ci].same == GK_CMP_SAME &&
	       c.prof.cell[ip].from == OMCID_BY_PROFILE && c.prof.cell[ip].own.src == 1 && c.prof.cell[ip].under_from == OMCID_BY_MODEL &&
	       c.prof.cell[ip].same == GK_CMP_DIFFERS && has_word(&c, "-i", "9"),
	       "persona halves: the settings — the card identity 1 (dv's) and the IOP mask 9 (dv's 5) — their `list policy` items "
	       "0 and 1, the model's member under each, `same` as the resolver judged the items");
	expect(omcid_test_pol(&c.prof.under.policy, 0, 0, 0, 0, OMCID_PQ_ANIG_TEST_ANY) &&
	       omcid_test_pol(&c.prof.policy, OMCID_UC_4, 0, 0, 0, 0) &&
	       c.prof.under.unsupported == OMCID_UNSUP_DEFAULT && c.prof.under.unsupported_from == OMCID_BY_MODULE &&
	       c.prof.unsupported == OMCID_UNSUP_REFUSE && c.prof.unsupported_from == OMCID_BY_PROFILE &&
	       !c.prof.under.dying_gasp && c.prof.under.dying_gasp_by == OMCID_BY_MODEL && c.prof.dying_gasp &&
	       c.prof.dying_gasp_by == OMCID_BY_PROFILE,
	       "persona halves: the policy the layers give (dv's: ANI-G test any, the module's answer rule, its Dying Gasp off) is "
	       "kept beside the policy in force after the owner's items (unknown class 4, the test off, refuse, Dying Gasp on)");
	expect(c.prof.fact_sw[OMNG_PL_MODEL][OMCID_PF_FIXED] == 1u && c.prof.fact_sw[OMNG_PL_FAMILY][OMCID_PF_KNOWN] == 1u &&
	       c.prof.fact_sw[OMNG_PL_MODEL][OMCID_PF_POLICY] == 0u && c.prof.rows[OMNG_PROW_SWITCH].state[0] == OMCID_CS_APPLIED &&
	       c.prof.rows[OMNG_PROW_SWITCH].state[1] == OMCID_CS_APPLIED,
	       "persona halves: the owner's fact switches kept as he wrote them — +model.fixed_answers and +family.known_classes, "
	       "both applied (dv is automatic: its provisional fixed answers are held whoever chose it, W1440 S1)");
	small_end();
}
OMCID_UTEST(t_persona_resolve_halves);

/* ================================================================================================ R4 */
static void t_persona_resolve_r4(void)
{
	static struct omcid_cfg c;
	static const struct rkv own_tpl[] = { ID("TEST", "TPLX"), END };
	static const struct rkv named[] = { ID("TEST", "TPLX"), { "gpon.onu.mib_file", "custom.ini" }, { "gpon.onu.pon_slot", "9" },
					    { "gpon.onu.ip_hosts", "4" }, { "gpon.onu.uni_type", "veip" }, END };
	static const struct rkv dm[] = { { "gpon.onu.persona", "dm" }, END };
	static const struct rkv dm_own[] = { { "gpon.onu.persona", "dm" }, { "gpon.onu.pon_slot", "2" }, { "gpon.onu.uni_type", "pptp" }, END };
	static const struct rkv dm_named[] = { { "gpon.onu.persona", "dm" }, { "gpon.onu.mib_file", "custom.ini" }, END };
	static const struct rkv du[] = { { "gpon.onu.persona", "du" }, END };
	static const struct rkv du_own[] = { { "gpon.onu.persona", "du" }, { "gpon.onu.uni_type", "pptp" }, END };
	/*@ W1334 §5.6 R4 (part O4a): the owner's uni_type, pon_slot and ip_hosts over the base's own template */
	static const struct rkv own_same[] = { ID("TEST", "TPLX"), { "gpon.onu.uni_type", "PPTP" }, { "gpon.onu.pon_slot", "4" },
					       { "gpon.onu.ip_hosts", "3" }, END };
	static const struct rkv own_veip[] = { ID("TEST", "TPLX"), { "gpon.onu.uni_type", "veip" }, { "gpon.onu.veip_layout", "prx126" },
					       END };
	struct omcid_profile was;
	const struct me_class *k;
	bool had = omcid_profile_get() != NULL;
	if (had)
		was = *omcid_profile_get();
	if (!small_use())
		return;
	/* (b) the base's own template */
	rv(&c, own_tpl, NULL);
	omcid_profile_set(&c.prof);
	expect(c.prof.base && str_eq(c.prof.base->name, "dt") && str_eq(c.tmpl, "persona:dt") && c.tmpl_src == OMCID_SRC_PERSONA &&
	       c.prof.shape[OMCID_SH_TEMPLATE].from == OMCID_BY_MODEL && c.prof.shape_device && c.xf.slot < 0 && !c.xf.ip_hosts &&
	       omcid_persona_sink(329) && omcid_persona_router() == 11 && omcid_persona_shape_in_force() &&
	       (k = omcid_persona_class(65400)) != NULL && k->class_id == 65400,
	       "persona resolve R4 (b): the base's own template — no transform; its sinks, its router point and its own classes apply");
	/* (a) a template the owner names: the SHAPE only is replaced */
	rv(&c, named, NULL);
	omcid_profile_set(&c.prof);
	expect(c.prof.base && str_eq(c.prof.base->name, "dt") && str_eq(c.tmpl, "/etc/mibs/custom.ini") && c.tmpl_src == OMCID_SRC_UCI &&
	       c.prof.shape[OMCID_SH_TEMPLATE].from == OMCID_BY_UNIT && !c.prof.shape_device && c.xf.slot == 9 && c.xf.ip_hosts == 4 && !c.xf.prx126 &&
	       c.prof.unsupported == OMCID_UNSUP_SUCCESS && omcid_persona_unsupported() == OMCID_UNSUP_SUCCESS,
	       "persona resolve R4 (a): a named template replaces the shape — with the owner's slot and IP hosts — and the base "
	       "stays in force (its answer rule)");
	expect(!omcid_persona_sink(329) && omcid_persona_router() == 0 && !omcid_persona_shape_in_force() &&
	       omcid_test_why(&c.prof, T_DEV(&c.prof), OMCID_PF_SINK) == OMCID_PW_SHAPE && omcid_test_why(&c.prof, T_DEV(&c.prof), OMCID_PF_ROUTER) == OMCID_PW_SHAPE &&
	       (k = omcid_persona_class(65400)) != NULL && k->class_id == 65400 && omcid_persona_class_at(0) == k &&
	       !omcid_persona_class_at(1),
	       "persona resolve R4 (a): the base's shape-bound facts — its sinks, its router point — do not apply under a named "
	       "template; its own classes still register");
	/* (c) the module's template: the one the base names, with the base's slot / IP hosts; the owner's first */
	rv(&c, dm, NULL);
	expect(str_eq(c.tmpl, "/etc/mibs/data_1v_8q.ini") && c.tmpl_src == OMCID_SRC_PERSONA && c.prof.shape[OMCID_SH_TEMPLATE].from == OMCID_BY_MODEL &&
	       !c.prof.shape_device && c.xf.slot == 7 && c.xf.ip_hosts == 3,
	       "persona resolve R4 (c): the module's template the base names, with the base's slot and IP hosts");
	rv(&c, dm_own, NULL);
	expect(str_eq(c.tmpl, "/etc/mibs/data_1g_8q_us1280_ds512.ini") && c.tmpl_src == OMCID_SRC_AUTO && c.xf.slot == 2 &&
	       c.xf.ip_hosts == 3,
	       "persona resolve R4 (c): the owner's slot comes before the base's (R3); his port type wins over a template the base "
	       "names and states no port type for — the automatic one for his word, the base's IP hosts over it (W1334 §5.6 R4)");
	rv(&c, dm_named, NULL);
	expect(str_eq(c.tmpl, "/etc/mibs/custom.ini") && c.prof.shape[OMCID_SH_TEMPLATE].from == OMCID_BY_UNIT && c.xf.slot < 0 && !c.xf.ip_hosts,
	       "persona resolve R4 (a) over (c): the owner's template first; the base's slot and IP hosts shape the base's "
	       "template alone");
	/* (c) the automatic template, by the port type: the owner's -> the base's -> pptp */
	rv(&c, du, NULL);
	expect(str_eq(c.tmpl, "/etc/mibs/data_1v_8q.ini") && c.tmpl_src == OMCID_SRC_AUTO && c.prof.shape[OMCID_SH_TEMPLATE].from == OMCID_BY_MODULE &&
	       c.xf.prx126 && c.xf.slot == 14, "persona resolve R4 (c): the automatic template for the base's port type (veip, "
	       "its prx126 layout)");
	rv(&c, du_own, NULL);
	expect(str_eq(c.tmpl, "/etc/mibs/data_1g_8q_us1280_ds512.ini") && !c.xf.prx126 && c.xf.slot < 0,
	       "persona resolve R4 (c): the owner's port type comes before the base's");
	/*@ W1334 §5.6 R4 (part O4a): under the base's OWN template — his port type equal to its router point's keeps the text (C3),
	 * his slot and IP hosts transform it; another port type sets the text aside for the module's automatic template */
	rv(&c, own_same, NULL);
	omcid_profile_set(&c.prof);
	expect(str_eq(c.tmpl, "persona:dt") && c.tmpl_src == OMCID_SRC_PERSONA && c.prof.shape_device && c.xf.slot == 4 &&
	       c.xf.ip_hosts == 3 && c.xf.active && !c.xf.prx126 && omcid_persona_sink(329) && omcid_persona_router() == 11 &&
	       str_eq(omcid_prof_shape_uni(c.prof.base), "pptp"),
	       "persona resolve R4 (b): the owner's port type equal to the base's own template's keeps it (C3), and his slot and IP "
	       "hosts transform that text — its sinks and router point still apply");
	rv(&c, own_veip, NULL);
	omcid_profile_set(&c.prof);
	expect(str_eq(c.tmpl, "/etc/mibs/data_1v_8q.ini") && c.tmpl_src == OMCID_SRC_AUTO && c.prof.shape[OMCID_SH_TEMPLATE].from == OMCID_BY_MODULE &&
	       !c.prof.shape_device && c.xf.prx126 && c.xf.slot == 14 && !omcid_persona_sink(329) && omcid_persona_router() == 0 &&
	       !omcid_persona_shape_in_force() &&
	       omcid_test_why(&c.prof, T_DEV(&c.prof), OMCID_PF_SINK) == OMCID_PW_SHAPE && c.prof.base &&
	       str_eq(c.prof.base->name, "dt") && c.prof.unsupported == OMCID_UNSUP_SUCCESS,
	       "persona resolve R4 (c): the owner's port type differing from the base's own template's wins — the module's VEIP "
	       "template with his layout; the base stays in force, its shape-bound facts do not apply");
	omcid_profile_set(had ? &was : NULL);
	small_end();
}
OMCID_UTEST(t_persona_resolve_r4);

/* ===================================================================================================== THE SHAPE'S HALVES */
/* owner.json's state of option uci (the daemon's own renderer over the configuration c): "" = no row */
static const char *shape_state(const struct omcid_cfg *c, const char *uci)
{
	static char buf[16384], st[16];
	struct omcid_rbjson j;
	char key[64];
	const char *p, *q;
	strbuf sb;
	sb_init(&sb, buf, sizeof buf);
	sb_putc(&sb, '{');
	omcid_profile_owner_render(omcid_rbjson_init(&j, &sb, false), c, NULL);
	sb_putc(&sb, '}');
	snprintf(key, sizeof key, "\"uci\":\"%s\"", uci);
	st[0] = 0;
	if (!sb_ok(&sb) || !(p = strstr(buf, key)) || !(p = strstr(p, "\"state\":\"")) || !(q = strchr(p += 9, '"')) ||
	    (size_t)(q - p) >= sizeof st)
		return st;
	memcpy(st, p, (size_t)(q - p));
	st[q - p] = 0;
	return st;
}

static bool sh_is(const struct omcid_cfg *c, u32 i, u8 store, bool taken, const char *under, u8 under_from, u8 same, u8 from)
{
	const struct omcid_prof_shape *r = &c->prof.shape[i];
	return r->own.store == store && r->own.taken == taken && r->own.src == (u8)i &&
	       (taken && i != OMCID_SH_TEMPLATE ? r->own.len > 0 : !r->own.len) &&
	       (under ? r->under && str_eq(r->under, under) : !r->under) && r->under_from == under_from && r->same == same &&
	       r->from == from;
}

static void t_persona_resolve_shape_halves(void)
{
	static struct omcid_cfg c;
	static const struct rkv own_tpl[] = { ID("TEST", "TPLX"), END };
	static const struct rkv own_same[] = { ID("TEST", "TPLX"), { "gpon.onu.uni_type", "PPTP" }, { "gpon.onu.pon_slot", "4" },
					       { "gpon.onu.ip_hosts", "3" }, END };
	static const struct rkv named[] = { ID("TEST", "TPLX"), { "gpon.onu.mib_file", "custom.ini" }, { "gpon.onu.uni_type", "veip" },
					    END };
	static const struct rkv dm[] = { { "gpon.onu.persona", "dm" }, END };
	/* the owner's slot and IP hosts equal to the base's (dm: 7, 3) — and his IP hosts 1 under a base that states 3 */
	static const struct rkv dm_eq[] = { { "gpon.onu.persona", "dm" }, { "gpon.onu.pon_slot", "7" }, { "gpon.onu.ip_hosts", "3" }, END };
	static const struct rkv dm_one[] = { { "gpon.onu.persona", "dm" }, { "gpon.onu.ip_hosts", "1" }, END };
	/* ... the same slot and IP hosts under a text he names: the base's do not apply there — under him the template's own */
	static const struct rkv dm_named[] = { { "gpon.onu.persona", "dm" }, { "gpon.onu.mib_file", "data_1v_8q.ini" },
					       { "gpon.onu.pon_slot", "7" }, { "gpon.onu.ip_hosts", "3" }, END };
	/* auto.ini names the automatic choice: the base's own source */
	static const struct rkv dm_auto[] = { { "gpon.onu.persona", "dm" }, { "gpon.onu.mib_file", "auto.ini" }, END };
	/* du (veip, prx126 — its slot 14): the owner's layout and slot equal to what the base gives */
	static const struct rkv du_eq[] = { { "gpon.onu.persona", "du" }, { "gpon.onu.veip_layout", "PRX126" }, { "gpon.onu.pon_slot", "14" },
					    END };
	/* ONE grammar, the step's — a template name THE validator refuses (a path) is no value: not
	 * loaded, never quoted, refused in the validator's words; a name with a blank inside is a file name the step loads */ /*@ W1334 part O5c (W1422 L12) */
	static const struct rkv bad_tpl[] = { { "gpon.onu.persona", "dm" }, { "gpon.onu.mib_file", "../x y.ini" }, END };
	static const struct rkv blank_tpl[] = { { "gpon.onu.persona", "dm" }, { "gpon.onu.mib_file", "x y.ini" }, END };
	/* refused: a port type that is no word, a slot out of range, IP hosts out of range */
	static const struct rkv bad[] = { { "gpon.onu.persona", "dm" }, { "gpon.onu.uni_type", "bridge" }, { "gpon.onu.pon_slot", "300" },
					  { "gpon.onu.ip_hosts", "11" }, END };
	const char *ft = NULL;
	if (!small_use())
		return;

	rv(&c, own_tpl, NULL);
	ft = c.prof.base ? c.prof.base->mib_file : NULL;
	expect(ft && sh_is(&c, OMCID_SH_TEMPLATE, OMCID_BY_MODULE, false, ft, OMCID_BY_MODEL, GK_CMP_NONE, OMCID_BY_MODEL) &&
	       sh_is(&c, OMCID_SH_UNI_TYPE, OMCID_BY_MODULE, false, "pptp", OMCID_BY_MODEL, GK_CMP_NONE, OMCID_BY_MODEL) &&
	       sh_is(&c, OMCID_SH_PON_SLOT, OMCID_BY_MODULE, false, NULL, OMCID_BY_MODULE, GK_CMP_NONE, OMCID_BY_MODULE) &&
	       sh_is(&c, OMCID_SH_IP_HOSTS, OMCID_BY_MODULE, false, "1", OMCID_BY_MODULE, GK_CMP_NONE, OMCID_BY_MODULE),
	       "persona shape halves: no owner's option — the base's own text and its port type under nobody, in force from the "
	       "model; no slot / IP hosts stated: the template's own (the module's)");

	rv(&c, own_same, NULL);
	expect(c.tmpl_src == OMCID_SRC_PERSONA &&
	       sh_is(&c, OMCID_SH_UNI_TYPE, OMCID_BY_UNIT, true, "pptp", OMCID_BY_MODEL, GK_CMP_SAME, OMCID_BY_UNIT) &&
	       sh_is(&c, OMCID_SH_PON_SLOT, OMCID_BY_UNIT, true, NULL, OMCID_BY_MODULE, GK_CMP_DIFFERS, OMCID_BY_UNIT) &&
	       sh_is(&c, OMCID_SH_IP_HOSTS, OMCID_BY_UNIT, true, "1", OMCID_BY_MODULE, GK_CMP_DIFFERS, OMCID_BY_UNIT) &&
	       str_eq(shape_state(&c, "gpon.onu.uni_type"), "same") && str_eq(shape_state(&c, "gpon.onu.pon_slot"), "applied"),
	       "persona shape halves: his port type PPTP equal to the base's own text's (as the step reads it) — `same`, the text "
	       "kept (C3); his slot and IP hosts over the template's own: `same` false; owner.json reads the kept `same`");

	rv(&c, named, NULL);
	expect(c.tmpl_src == OMCID_SRC_UCI &&
	       sh_is(&c, OMCID_SH_TEMPLATE, OMCID_BY_UNIT, true, OMCID_CFG_AUTO_VEIP, OMCID_BY_MODULE, GK_CMP_DIFFERS, OMCID_BY_UNIT) &&
	       c.prof.shape[OMCID_SH_UNI_TYPE].from == OMCID_BY_UNIT && c.prof.shape[OMCID_SH_VEIP_LAYOUT].from == OMCID_BY_UNIT &&
	       str_eq(shape_state(&c, "gpon.onu.mib_file"), "applied") && str_eq(shape_state(&c, "gpon.onu.uni_type"), "unused"),
	       "persona shape halves: a text he names — under it what the base gives were it removed (his VEIP counted: the module's "
	       "automatic VEIP template); `same` false, the port type and the layout the text's (from unit)");

	rv(&c, dm, NULL);
	expect(sh_is(&c, OMCID_SH_TEMPLATE, OMCID_BY_MODULE, false, "data_1v_8q.ini", OMCID_BY_MODEL, GK_CMP_NONE, OMCID_BY_MODEL) &&
	       sh_is(&c, OMCID_SH_PON_SLOT, OMCID_BY_MODULE, false, "7", OMCID_BY_MODEL, GK_CMP_NONE, OMCID_BY_MODEL) &&
	       sh_is(&c, OMCID_SH_IP_HOSTS, OMCID_BY_MODULE, false, "3", OMCID_BY_MODEL, GK_CMP_NONE, OMCID_BY_MODEL) &&
	       c.xf.slot == 7 && c.xf.ip_hosts == 3,
	       "persona shape halves: the module template the base names, its slot and IP hosts — under nobody, in force (as before)");

	rv(&c, dm_eq, NULL);
	expect(c.xf.slot == 7 && c.xf.ip_hosts == 3 &&
	       sh_is(&c, OMCID_SH_PON_SLOT, OMCID_BY_UNIT, true, "7", OMCID_BY_MODEL, GK_CMP_SAME, OMCID_BY_UNIT) &&
	       sh_is(&c, OMCID_SH_IP_HOSTS, OMCID_BY_UNIT, true, "3", OMCID_BY_MODEL, GK_CMP_SAME, OMCID_BY_UNIT) &&
	       str_eq(shape_state(&c, "gpon.onu.pon_slot"), "same") && str_eq(shape_state(&c, "gpon.onu.ip_hosts"), "same"),
	       "persona shape halves: his slot and IP hosts EQUAL TO THE BASE'S — removing them changes nothing: `same` (the "
	       "rule's correction: the slot was always `applied`, the IP hosts compared with the module's 1)");

	rv(&c, dm_one, NULL);
	expect(c.xf.ip_hosts == 0 &&
	       sh_is(&c, OMCID_SH_IP_HOSTS, OMCID_BY_UNIT, true, "3", OMCID_BY_MODEL, GK_CMP_DIFFERS, OMCID_BY_UNIT) &&
	       str_eq(shape_state(&c, "gpon.onu.ip_hosts"), "applied"),
	       "persona shape halves: his IP hosts 1 under a base that states 3 OVERRIDES it (the template's one in force): `applied` "
	       "(the rule's correction: it compared with the module's 1)");

	rv(&c, dm_named, NULL);
	expect(c.tmpl_src == OMCID_SRC_UCI && c.xf.slot == 7 && c.xf.ip_hosts == 3 &&
	       sh_is(&c, OMCID_SH_TEMPLATE, OMCID_BY_UNIT, true, "data_1v_8q.ini", OMCID_BY_MODEL, GK_CMP_DIFFERS, OMCID_BY_UNIT) &&
	       sh_is(&c, OMCID_SH_PON_SLOT, OMCID_BY_UNIT, true, NULL, OMCID_BY_MODULE, GK_CMP_DIFFERS, OMCID_BY_UNIT) &&
	       sh_is(&c, OMCID_SH_IP_HOSTS, OMCID_BY_UNIT, true, "1", OMCID_BY_MODULE, GK_CMP_DIFFERS, OMCID_BY_UNIT) &&
	       str_eq(shape_state(&c, "gpon.onu.mib_file"), "applied") && str_eq(shape_state(&c, "gpon.onu.pon_slot"), "applied"),
	       "persona shape halves: the template the base names, named by him by the same name — its SOURCE is his: `same` false; "
	       "under his text the base's slot and IP hosts do not apply, so his 7 / 3 are judged against the template's own");

	rv(&c, dm_auto, NULL);
	expect(c.tmpl_src == OMCID_SRC_PERSONA &&
	       sh_is(&c, OMCID_SH_TEMPLATE, OMCID_BY_UNIT, true, "data_1v_8q.ini", OMCID_BY_MODEL, GK_CMP_SAME, OMCID_BY_MODEL) &&
	       str_eq(shape_state(&c, "gpon.onu.mib_file"), "same"),
	       "persona shape halves: auto.ini names the automatic choice — the base's own source: `same`");

	rv(&c, du_eq, NULL);
	expect(c.xf.prx126 && c.xf.slot == 14 &&
	       sh_is(&c, OMCID_SH_VEIP_LAYOUT, OMCID_BY_UNIT, true, "prx126", OMCID_BY_MODEL, GK_CMP_SAME, OMCID_BY_UNIT) &&
	       sh_is(&c, OMCID_SH_PON_SLOT, OMCID_BY_UNIT, true, "14", OMCID_BY_MODULE, GK_CMP_SAME, OMCID_BY_UNIT),
	       "persona shape halves: his layout PRX126 (as the step reads it) equal to the base's; his slot 14 equal to the prx126 "
	       "layout's own — `same` both");

	rv(&c, bad, NULL);
	expect(sh_is(&c, OMCID_SH_UNI_TYPE, OMCID_BY_UNIT, false, NULL, OMCID_BY_MODEL, GK_CMP_NONE, OMCID_BY_MODEL) &&
	       sh_is(&c, OMCID_SH_PON_SLOT, OMCID_BY_UNIT, false, "7", OMCID_BY_MODEL, GK_CMP_NONE, OMCID_BY_MODEL) &&
	       sh_is(&c, OMCID_SH_IP_HOSTS, OMCID_BY_UNIT, false, "3", OMCID_BY_MODEL, GK_CMP_NONE, OMCID_BY_MODULE) &&
	       c.xf.slot == 7 && c.xf.ip_hosts == 0 && str_eq(shape_state(&c, "gpon.onu.pon_slot"), "refused"),
	       "persona shape halves: refused options — kept as his statements (store unit, refused), `same` none; under him what "
	       "the base gives (the module template it names states no port type); in force the base's slot, and no IP hosts "
	       "added — a refused IP hosts option sets the base's aside, as before");
	rv(&c, bad_tpl, NULL);
	expect(c.mib_bad && c.tmpl_src == OMCID_SRC_PERSONA && str_eq(c.tmpl, "/etc/mibs/data_1v_8q.ini") &&
	       sh_is(&c, OMCID_SH_TEMPLATE, OMCID_BY_UNIT, false, "data_1v_8q.ini", OMCID_BY_MODEL, GK_CMP_NONE, OMCID_BY_MODEL) &&
	       str_eq(shape_state(&c, "gpon.onu.mib_file"), "refused"),
	       "persona shape halves: a template name THE validator refuses (a path) — not loaded: the base's own source in force, "
	       "kept as his statement but not taken (`same` none, never quoted), refused in owner.json (W1334 part O5c: one grammar)");
	rv(&c, blank_tpl, NULL);
	expect(!c.mib_bad && c.tmpl_src == OMCID_SRC_UCI && str_eq(c.tmpl, "/etc/mibs/x y.ini") &&
	       sh_is(&c, OMCID_SH_TEMPLATE, OMCID_BY_UNIT, true, "data_1v_8q.ini", OMCID_BY_MODEL, GK_CMP_DIFFERS, OMCID_BY_UNIT) &&
	       str_eq(shape_state(&c, "gpon.onu.mib_file"), "applied"),
	       "persona shape halves: a template name with a blank inside is a file of /etc/mibs the step loads — taken, in force");
	rv(&c, own_same, NULL);
	expect(c.prof.shape[OMCID_SH_UNI_TYPE].own.len == 4 && !memcmp(c.prof.shape[OMCID_SH_UNI_TYPE].own.bytes, "pptp", 4) &&
	       c.prof.shape[OMCID_SH_PON_SLOT].own.len == 1 && c.prof.shape[OMCID_SH_PON_SLOT].own.bytes[0] == '4',
	       "persona shape halves: the value the step reads is kept as his statement's bytes (PPTP reads pptp; the slot as written)");
	small_end();
}
OMCID_UTEST(t_persona_resolve_shape_halves);

/* ONE grammar for the shape words — the loader keeps a model's port type and VEIP layout in the row's
 * own spelling (THE validator reads them in any case), so every reader of the model compares words, never cases */ /*@ W1334 part O5c (W1422 L5) */
static void t_persona_resolve_word_case(void)
{
	static char t[] = "{'format': 4, 'devices': [{'name': 'dk', 'label': 'Dev k', 'uni_type': 'VEIP', 'veip_layout': 'PrX126'}], "
			  "'families': [{'name': 'sy', 'label': 'SY', 'maker': 'MY', 'software': 'sy stack', 'maker_codes': ['SYSY']}]}";
	static const struct rkv dk[] = { { "gpon.onu.persona", "dk" }, END };
	static struct omcid_cfg c;
	const struct omcid_library *l;
	const struct omcid_persona *d;
	for (char *s = t; *s; s++)
		if (*s == '\'')
			*s = '"';
	omcid_test_lib_sweep();
	l = omcid_test_lib_load(t, NULL, NULL, NULL);
	d = l && l->loaded ? omcid_persona_device("dk") : NULL;
	if (!d)
		SAY("  persona resolve word case: the library: %s\n", l ? l->error : "no memory");
	rv(&c, dk, NULL);
	expect(d && d->uni_type && str_eq(d->uni_type, "veip") && d->veip_layout && str_eq(d->veip_layout, "prx126") &&
	       c.prof.base == d && str_eq(c.tmpl, "/etc/mibs/data_1v_8q.ini") && c.xf.prx126 && c.xf.slot == 14,
	       "persona resolve word case: a model's VEIP / PrX126 load as the words veip / prx126 (the row's own spelling) and "
	       "shape the module's VEIP template, prx126, slot 14");
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_persona_resolve_word_case);

/* ================================================================================================ (A): a model LEAVES a family fact */
static void t_persona_resolve_leaves(void)
{
	static struct omcid_cfg c, k;
	static const struct rkv dl[] = { { "gpon.onu.persona", "dl" }, END };
	static const struct rkv dk[] = { { "gpon.onu.persona", "dk" }, END };
	static const struct rkv dl_sw[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "dl" },
					    { "gpon.u_t.fact", "+family.fixed_answers -family.refusals -family.policy" }, END };
	const struct omcid_persona *b;
	if (!leaves_use())
		return;
	rv(&c, dl, NULL);
	rv(&k, dk, NULL);
	b = c.prof.base;
	expect(b && str_eq(b->name, "dl") && b->leaves == (1u << OMCID_PF_FIXED | 1u << OMCID_PF_REFUSALS) && k.prof.base &&
	       !k.prof.base->leaves && c.prof.family && str_eq(c.prof.family->name, "sz") && c.prof.family_by == OMCID_FAM_MODEL,
	       "persona resolve leaves: the loader reads a model's leaves (its family's fixed answers and refusals); dk has none");
	expect(omcid_test_why(&c.prof, T_STK(&c.prof), OMCID_PF_FIXED) == OMCID_PW_LEAVES &&
	       omcid_test_why(&c.prof, T_STK(&c.prof), OMCID_PF_REFUSALS) == OMCID_PW_LEAVES &&
	       omcid_test_why(&c.prof, T_STK(&c.prof), OMCID_PF_POLICY) == OMCID_PW_NONE &&
	       omcid_test_why(&k.prof, T_STK(&k.prof), OMCID_PF_FIXED) == OMCID_PW_NONE &&
	       omcid_test_why(&k.prof, T_STK(&k.prof), OMCID_PF_REFUSALS) == OMCID_PW_NONE &&
	       str_eq(omcid_profile_why_text(OMCID_PW_LEAVES), "the model leaves it"),
	       "persona resolve leaves: (A) sets the family's statement of a left kind aside (\"the model leaves it\"); its other facts, "
	       "and the same family under a model that leaves nothing, stay in force");
	expect(c.prof.base_key[0] && !str_eq(c.prof.base_key, k.prof.base_key),
	       "persona resolve leaves: the base key covers the model's leaves");
	rv(&c, dl_sw, NULL);
	expect(c.prof.profile && c.prof.rows[OMNG_PROW_SWITCH].n == 3 &&
	       c.prof.rows[OMNG_PROW_SWITCH].state[0] == OMCID_CS_SAME && c.prof.rows[OMNG_PROW_SWITCH].why[0] == OMCID_RW_NO_EFFECT &&
	       c.prof.rows[OMNG_PROW_SWITCH].state[1] == OMCID_CS_SAME && c.prof.rows[OMNG_PROW_SWITCH].why[1] == OMCID_RW_NO_EFFECT &&
	       c.prof.rows[OMNG_PROW_SWITCH].state[2] != OMCID_CS_SAME &&
	       omcid_test_why(&c.prof, T_STK(&c.prof), OMCID_PF_FIXED) == OMCID_PW_LEAVES &&
	       omcid_test_why(&c.prof, T_STK(&c.prof), OMCID_PF_POLICY) == OMCID_PW_ASIDE,
	       "persona resolve leaves: the owner's switch on a fact the model leaves changes nothing (`same`) — + does not bring it "
	       "back, - has nothing to set aside; a switch on another fact of the family still counts");
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_persona_resolve_leaves);

/* ================================================================================================ R5: the rows at their sites */
static struct omci_ctx C;
static struct mib M;
static struct cap K;
static u16 g_tci = 0x7400;
static u64 g_mono = 100;
static bool mono(void *user, u64 *s)
{
	(void)user;
	*s = g_mono;
	return true;
}

/* a MIB of the test's own under the configuration's profile (the daemon's order: the profile set, then the MIB built) */
static void fix(const struct omcid_cfg *c)
{
	struct omcid_oltreq_hooks h;
	omcid_test_persona_set(NULL);
	omcid_test_stack_set(NULL);
	omcid_profile_set(&c->prof);
	mib_init(&M);
	cap_ctx(&C, &M, &K);
	K.fake = true;
	omcid_omcc_version_set(0xa0);
	omci_tbl_clock_set(NULL);
	omcid_svc_doc_at(NULL);
	omcid_svc_init(&C);
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	(void)mib_me_create(&M, 256, 0, NULL);
	(void)mib_me_create(&M, 257, 0, NULL);
	(void)mib_me_create(&M, 263, 0x8001, NULL);
	(void)mib_me_create(&M, 278, 0xff00, NULL);
	memset(&h, 0, sizeof h);
	h.mono_s = mono;
	omcid_oltreq_hooks_set(&h);
	omcid_asked_init(4243, NULL);
}
static void fix_done(void)
{
	omcid_ident_set(NULL);
	omcid_oltreq_hooks_set(NULL);
	omcid_test_persona_set(NULL);
	omcid_test_stack_set(NULL);
}

static struct omci_msg g_r;
static u8 g_rsp[OMCI_FRAME_MAX];
static u8 send_o(u8 origin, u8 action, u16 cls, u16 inst, const u8 *c, u32 n)
{
	u8 prev = omcid_mib_origin(&M, origin);
	int rc = xfer(&C, &M, g_tci++, action, cls, inst, c, n, g_rsp, &g_r);
	omcid_mib_origin(&M, prev);
	return rc == 0 && g_r.content_len ? g_r.content[0] : 0xff;
}
static u8 olt(u8 action, u16 cls, u16 inst, const u8 *c, u32 n) { return send_o(OMCID_ORIGIN_OLT, action, cls, inst, c, n); }
static u8 olt_get(u16 cls, u16 inst, u16 mask)
{
	u8 c[2];
	set_be16(c, mask);
	return olt(OMCI_ACT_GET, cls, inst, c, 2);
}
static const struct omcid_asked_row *arow(u16 cls, u8 action, u8 kind)
{
	const struct omcid_asked_row *r;
	for (u32 i = 0; (r = omcid_asked_row_at(i)) != NULL; i++)
		if (r->cls == cls && r->action == action && r->kind == kind)
			return r;
	return NULL;
}

static void t_persona_resolve_r5(void)
{
	static struct omcid_cfg c;
	static const struct rkv none[] = { ID("TEST", "OTHER"), END };
	const struct omcid_asked_row *r;
	const struct omcid_lib_class *lc;
	struct me *ani;
	u8 before[OMCID_ME_DATA_MAX], b[16];
	if (!small_use())
		return;

	/* ---- the quirks: (the base's when it states any or the profile answers by its own rule, else the stack's) + / - rows */
	{
		static const struct rkv dev[] = { ID("TEST", "DEVMODEL"), END };
		/* (the row that is no row comes FIRST: the rows after it must still be read) */
		static const struct rkv rows[] = { ID("TEST", "DEVMODEL"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "nosuchword=on cp_type_any=on ani_g_test_any_select=off ani_g_test_any_select=on table_with_others=stock" }, END };
		static const struct rkv stk[] = { ID("TEST", "OTHER"), END };
		static const struct rkv stk_strict[] = { ID("TEST", "OTHER"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "unsupported=refuse" }, END };
		rv(&c, dev, SN_SX);
		expect(omcid_test_pol(&c.prof.policy, 0, 0, 0, 0, OMCID_PQ_ANIG_TEST_ANY) && c.prof.policy_slot == T_DEV(&c.prof) &&
		       omcid_test_why(&c.prof, T_STK(&c.prof), OMCID_PF_POLICY) == OMCID_PW_OWN_FACT,
		       "persona resolve R5 quirks: the base states its own: the stack's are not in force");
		rv(&c, rows, SN_SX);
		expect(omcid_test_pol(&c.prof.policy, 0, 0, 0, 0, OMCID_PQ_CP_TYPE_ANY) && c.prof.rows[OMNG_PROW_POLICY].n == 5 &&
		       c.prof.rows[OMNG_PROW_POLICY].state[0] == OMCID_CS_REFUSED && c.prof.rows[OMNG_PROW_POLICY].why[0] == OMCID_RW_GRAMMAR &&
		       c.prof.rows[OMNG_PROW_POLICY].state[1] == OMCID_CS_APPLIED && c.prof.rows[OMNG_PROW_POLICY].state[2] == OMCID_CS_APPLIED &&
		       c.prof.rows[OMNG_PROW_POLICY].state[3] == OMCID_CS_REFUSED && c.prof.rows[OMNG_PROW_POLICY].why[3] == OMCID_RW_TWICE &&
		       c.prof.rows[OMNG_PROW_POLICY].state[4] == OMCID_CS_SAME,
		       "persona resolve R5 quirks: a +row adds, a -row removes; a word named twice and a word that is none are "
		       "refused, a row that changes nothing is the same — and none costs another row");
		rv(&c, stk, SN_SX);
		expect(omcid_test_pol(&c.prof.policy, OMCID_UC_4, 0, 0, 0, 0) && c.prof.policy_slot == T_STK(&c.prof),
		       "persona resolve R5 quirks: no base: the stack's quirks apply");
		rv(&c, stk_strict, SN_SX);
		expect(!omcid_test_pol_words(&c.prof.policy) && omcid_test_why(&c.prof, T_STK(&c.prof), OMCID_PF_POLICY) == OMCID_PW_OWNER_RULE &&
		       !omcid_prof_on(&c.prof, OMCID_PF_FIXED, T_STK(&c.prof)) && omcid_prof_own_rule(&c.prof),
		       "persona resolve R5: a profile that answers by its own rule (the owner's persona_accept strict) shuts the "
		       "stack's quirks and facts out");
	}
	/* ---- a class row: through the dispatcher (the quirk unknown_class_4 answers 4 for a class outside the set) */
	{
		static const struct rkv rows[] = { ID("TEST", "OTHER"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.class", "257=absent 263=present 257=present" }, { "gpon.u_t.policy", "unknown_class=4" }, END };
		static const struct rkv quirk[] = { ID("TEST", "OTHER"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "unknown_class=4" }, END };
		rv(&c, quirk, NULL);
		fix(&c);
		expect(olt_get(257, 0, 0x8000) == OMCI_MR_OK, "persona resolve R5 class: with no class set every class is the stock "
		       "ONT's (the quirk alone refuses nothing)");
		rv(&c, rows, NULL);
		fix(&c);
		expect(c.prof.ncls == 1 && c.prof.rows[OMNG_PROW_CLASS].state[0] == OMCID_CS_APPLIED &&
		       c.prof.rows[OMNG_PROW_CLASS].state[1] == OMCID_CS_SAME && c.prof.rows[OMNG_PROW_CLASS].state[2] == OMCID_CS_REFUSED &&
		       olt_get(257, 0, 0x8000) == OMCI_MR_UNKNOWN_ME && g_r.content_len >= 1 && olt_get(256, 0, 0x8000) == OMCI_MR_OK,
		       "persona resolve R5 class: CLASS=absent — the OLT's request of that class is answered 4 (the stock ONT lacks "
		       "it); a row that says what holds already is the same; a second row of the class is refused");
		fix_done();
		/* ONE ROW A CLASS, whatever the first row's verdict — a row over a class an earlier row judged
		 * `same` names it too (as part O6j made it for the attribute rows): the second is refused, the class stays */ /*@ W1334 part O9 (a) */
		{
			static const struct rkv same_first[] = { ID("TEST", "OTHER"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" },
								 { "gpon.u_t.class", "263=present 263=absent" },
								 { "gpon.u_t.policy", "unknown_class=4" }, END };
			rv(&c, same_first, NULL);
			fix(&c);
			expect(c.prof.ncls == 0 && c.prof.rows[OMNG_PROW_CLASS].state[0] == OMCID_CS_SAME &&
			       c.prof.rows[OMNG_PROW_CLASS].state[1] == OMCID_CS_REFUSED &&
			       c.prof.rows[OMNG_PROW_CLASS].why[1] == OMCID_RW_TWICE && olt_get(263, 0x8001, 0x8000) == OMCI_MR_OK,
			       "persona resolve R5 class: a row over a class an earlier row judged the same is refused (an earlier row "
			       "already names it) — the class stays what the first said");
			fix_done();
		}
	}
	/* ---- an attribute row: in front of omcid_persona_class_fact (ME 278's Policy, read-only in the model: Set answers 9) */
	{
		static const struct rkv rows[] = { ID("TEST", "OTHER"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.attr", "278.3=rw 65400.1=rw 278.99=r 278.3=r 256.2=absent" }, END };
		const struct me *ts;
		rv(&c, none, NULL);
		fix(&c);
		set_be16(b, 0x2000);
		b[2] = 2;
		expect(olt(OMCI_ACT_SET, 278, 0xff00, b, 3) == OMCI_MR_ATTR_FAILED && !omcid_persona_class_fact(278),
		       "persona resolve R5 attr: without a row the Set of ME 278's Policy answers 9 (omcid's model: read-only)");
		rv(&c, rows, NULL);
		fix(&c);
		ts = mib_me_find(&M, 278, 0xff00);
		lc = omcid_persona_class_fact(278);
		expect(c.prof.nattr == 2 && c.prof.rows[OMNG_PROW_ATTR].state[0] == OMCID_CS_APPLIED &&
		       c.prof.rows[OMNG_PROW_ATTR].state[1] == OMCID_CS_REFUSED && c.prof.rows[OMNG_PROW_ATTR].why[1] == OMCID_RW_NO_CLASS &&
		       c.prof.rows[OMNG_PROW_ATTR].state[2] == OMCID_CS_REFUSED && c.prof.rows[OMNG_PROW_ATTR].why[2] == OMCID_RW_GRAMMAR &&
		       c.prof.rows[OMNG_PROW_ATTR].state[3] == OMCID_CS_REFUSED && c.prof.rows[OMNG_PROW_ATTR].why[3] == OMCID_RW_TWICE &&
		       c.prof.rows[OMNG_PROW_ATTR].state[4] == OMCID_CS_APPLIED,
		       "persona resolve R5 attr: a class omcid does not model, an attribute number that is none and a second row of "
		       "one attribute are refused and named — the other rows apply");
		expect(lc && (lc->wr_on & 0x2000u) && ts && olt(OMCI_ACT_SET, 278, 0xff00, b, 3) == OMCI_MR_OK && ts->data[4] == 2 &&
		       (lc = omcid_persona_class_fact(256)) != NULL && (lc->absent & 0x4000u) && (lc->unsupported & 0x4000u),
		       "persona resolve R5 attr: CLASS.N=rw — the OLT's Set of that attribute is carried out; CLASS.N=absent hides the "
		       "attribute from the OLT and keeps it (held: part O6i)");
		fix_done();
	}
	/* ---- an answer row: BEFORE every other path, nothing carried out; then the library's fixed answers */
	{
		static const struct rkv rows[] = { ID("TEST", "DEVMODEL"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.answer", "256.get=6 263.set.32769=0 45.create=0 256.get.0=1 310.get=5 256.get=3" }, END };
		static const struct rkv dev[] = { ID("TEST", "DEVMODEL"), END };
		bool have;
		rv(&c, dev, SN_SX);
		fix(&c);
		expect(olt_get(256, 0, 0xc000) == OMCI_MR_OK && g_r.content_len > 3 && arow(256, OMCI_ACT_GET, OMCID_ASK_CARRIED_OUT),
		       "persona resolve R5 answer: without a row the ONU-G Get is the engine's (carried out)");
		expect(olt_get(310, 7, 0x8000) == OMCI_MR_DEVICE_BUSY && (r = arow(310, OMCI_ACT_GET, OMCID_ASK_AS_OEM)) && !r->row[0],
		       "persona resolve R5 answer: the base's fixed answer (fixed_answers) answers the request before any other path; "
		       "the ledger reads as_oem");
		expect(olt_get(311, 7, 0x8000) != OMCI_MR_DEVICE_BUSY, "persona resolve R5 / R6 answer: the base's provisional fixed "
		       "answer is held back (an automatic base)");
		rv(&c, rows, SN_SX);
		fix(&c);
		expect(c.prof.nanswer == 5 && c.prof.rows[OMNG_PROW_ANSWER].state[5] == OMCID_CS_REFUSED &&
		       c.prof.rows[OMNG_PROW_ANSWER].why[5] == OMCID_RW_TWICE,
		       "persona resolve R5 answer: five rows in force; a second row of one request is refused");
		expect(olt_get(256, 1, 0xc000) == OMCI_MR_DEVICE_BUSY && g_r.content_len >= 1 &&
		       (r = arow(256, OMCI_ACT_GET, OMCID_ASK_OWNER)) && str_eq(r->row, "256.get=6") && r->result == OMCI_MR_DEVICE_BUSY,
		       "persona resolve R5 answer: the OLT gets the row's result; the ledger reads answer owner with the row's text");
		expect(olt_get(256, 0, 0xc000) == OMCI_MR_PROC_ERR, "persona resolve R5 answer: the instance's own row wins over the "
		       "class-wide one");
		ani = mib_me_find(&M, 263, 0x8001);
		have = ani != NULL;
		if (have)
			memcpy(before, ani->data, sizeof before);
		memset(b, 0, sizeof b);
		set_be16(b, 0x0200);   /* attribute 7 (the SF threshold) */
		b[2] = 0x09;
		expect(have && olt(OMCI_ACT_SET, 263, 0x8001, b, 3) == OMCI_MR_OK && (ani = mib_me_find(&M, 263, 0x8001)) &&
		       !memcmp(ani->data, before, sizeof before) && arow(263, OMCI_ACT_SET, OMCID_ASK_OWNER),
		       "persona resolve R5 answer: a Set a row answers 0 changes nothing in the MIB (nothing carried out)");
		expect(olt(OMCI_ACT_CREATE, 45, 0x0001, b, 8) == OMCI_MR_OK && !mib_me_find(&M, 45, 0x0001),
		       "persona resolve R5 answer: a Create a row answers 0 creates nothing");
		expect(olt_get(310, 7, 0x8000) == OMCI_MR_UNKNOWN_ME_INST && (r = arow(310, OMCI_ACT_GET, OMCID_ASK_OWNER)) &&
		       str_eq(r->row, "310.get=5"), "persona resolve R5 answer: the owner's row comes before the base's fixed answer");
		expect(send_o(OMCID_ORIGIN_CLI, OMCI_ACT_GET, 256, 0, (const u8 *)"\xc0\x00", 2) == OMCI_MR_OK,
		       "persona resolve R5 answer: the CLI's frame is never answered by a row");
		/* ... live: the rows gone, the engine answers again — no MIB rebuild between */
		rv(&c, dev, SN_SX);
		omcid_profile_set(&c.prof);
		expect(olt_get(256, 0, 0xc000) == OMCI_MR_OK && g_r.content_len > 3,
		       "persona resolve R5 answer: the rows removed (the profile set again, no rebuild) = the engine's answer again");
		fix_done();
	}
	/*@ ---- W1208: a row keyed on the request's attribute MASK (exactly that mask), and the MIB data sync a write answered 0
	 * here counts (the stock ONT's own rule on this path: W1201 §2.3) — the owner's rows and the base's fixed_answers */
	{
		static const struct rkv rows[] = { ID("TEST", "DEVMODEL"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.answer", "281.set=2 281.set/0x0080=0 281.get/0x8000=6 263.set.32769=6 263.set=5 263.set.32769/0x0200=4 45.delete=0 46.create=0 47.delete=3 282.get=0" }, END };
		static const struct rkv dev[] = { ID("TEST", "DEVMODEL"), END };
		u8 s0;
		rv(&c, dev, SN_SX);
		fix(&c);
		memset(b, 0, sizeof b);
		set_be16(b, 0x0080);
		s0 = mib_data_sync_get(&M);
		expect(olt(OMCI_ACT_SET, 312, 1, b, 6) == OMCI_MR_OK && mib_data_sync_get(&M) == (u8)(s0 + 1u) &&
		       (r = arow(312, OMCI_ACT_SET, OMCID_ASK_AS_OEM)) && r->result == OMCI_MR_OK,
		       "persona resolve R5 answer mask: the base's row of mask 0x0080 answers a Set of that mask 0, nothing carried out, "
		       "counted in the MIB data sync (as_oem)");
		set_be16(b, 0x00c0);
		s0 = mib_data_sync_get(&M);
		expect(olt(OMCI_ACT_SET, 312, 1, b, 6) == OMCI_MR_NOT_SUPPORTED && mib_data_sync_get(&M) == s0,
		       "persona resolve R5 answer mask: a Set whose mask holds 0x0080 among others is not that row's — the base's row "
		       "with no mask answers it (2); a refused write is not counted");
		rv(&c, rows, SN_SX);
		fix(&c);
		expect(c.prof.nanswer == 10 && c.prof.rows[OMNG_PROW_ANSWER].state[1] == OMCID_CS_APPLIED &&
		       c.prof.rows[OMNG_PROW_ANSWER].state[5] == OMCID_CS_APPLIED,
		       "persona resolve R5 answer mask: rows that differ only by their mask (or by none) are ten rows, none refused "
		       "(each row naming a mask listed AFTER its row naming none: the more specific wins whatever the order)");
		set_be16(b, 0x0080);
		s0 = mib_data_sync_get(&M);
		expect(olt(OMCI_ACT_SET, 281, 1, b, 6) == OMCI_MR_OK && mib_data_sync_get(&M) == (u8)(s0 + 1u) &&
		       (r = arow(281, OMCI_ACT_SET, OMCID_ASK_OWNER)) && str_eq(r->row, "281.set/0x0080=0"),
		       "persona resolve R5 answer mask: the owner's row 281.set/0x0080=0 answers a Set of mask 0x0080 with 0 and counts "
		       "it in the MIB data sync; the ledger reads the row's text with its mask");
		set_be16(b, 0x0040);
		s0 = mib_data_sync_get(&M);
		expect(olt(OMCI_ACT_SET, 281, 1, b, 6) == OMCI_MR_NOT_SUPPORTED && mib_data_sync_get(&M) == s0,
		       "persona resolve R5 answer mask: a Set of another mask takes the class-wide row (2), not counted");
		s0 = mib_data_sync_get(&M);
		expect(olt_get(281, 1, 0x8000) == OMCI_MR_DEVICE_BUSY && olt_get(281, 1, 0x4000) != OMCI_MR_DEVICE_BUSY &&
		       olt_get(282, 1, 0x8000) == OMCI_MR_OK && mib_data_sync_get(&M) == s0,
		       "persona resolve R5 answer mask: a Get takes the row of its mask (6), a Get of another mask not; a Get a row "
		       "answers 0 is not counted (no write)");
		set_be16(b, 0x0200);
		expect(olt(OMCI_ACT_SET, 263, 0x8001, b, 3) == 4,
		       "persona resolve R5 answer mask: the instance's own row naming the mask wins over the instance's row naming none "
		       "and the class-wide one");
		set_be16(b, 0x0100);
		expect(olt(OMCI_ACT_SET, 263, 0x8001, b, 3) == 6 && olt(OMCI_ACT_SET, 263, 0x8002, b, 3) == 5,
		       "persona resolve R5 answer mask: another mask takes the instance's row naming none, another instance the "
		       "class-wide row");
		s0 = mib_data_sync_get(&M);
		memset(b, 0, sizeof b);
		expect(olt(OMCI_ACT_DELETE, 45, 1, NULL, 0) == OMCI_MR_OK && olt(OMCI_ACT_CREATE, 46, 1, b, 8) == OMCI_MR_OK &&
		       mib_data_sync_get(&M) == (u8)(s0 + 2u) && !mib_me_find(&M, 46, 1),
		       "persona resolve R5 answer sync: a Delete and a Create a row answers 0 count in the MIB data sync (G.988: each "
		       "successful write) — the Create still creates nothing");
		s0 = mib_data_sync_get(&M);
		expect(olt(OMCI_ACT_DELETE, 47, 1, NULL, 0) == OMCI_MR_PARAM_ERR && mib_data_sync_get(&M) == s0,
		       "persona resolve R5 answer sync: a write a row answers with an error is not counted");
		fix_done();
	}
	small_end();
}
OMCID_UTEST(t_persona_resolve_r5);

/* ================================================================================================ R6 */
static void t_persona_resolve_r6(void)
{
	static struct omcid_cfg c;
	static const struct rkv by_id[] = { ID("TEST", "DEVMODEL"), END };
	static const struct rkv by_name[] = { ID("TEST", "DEVMODEL"), { "gpon.onu.persona", "dv" }, END };
	static const struct rkv plus[] = { ID("TEST", "DEVMODEL"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.fact", "+model.refusals +family.known_classes +model.policy +model.ext_lengths +model.refusals" }, END };
	static const struct rkv minus[] = { ID("TEST", "DEVMODEL"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.fact", "-model.fixed_answers -family.policy -model.policy -model.absent_classes" }, END };
	static const struct rkv nostack[] = { ID("TEST", "OTHER"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.fact", "-family.policy +model.refusals" }, END };
	const struct omcid_persona *d, *s;
	const struct omcid_prof_rows *l;
	u8 res = 0;
	if (!small_use())
		return;
	rv(&c, by_id, NULL);
	d = c.prof.base;
	s = c.prof.family;
	{
		u32 dprov = 0, sprov = 0;
		for (u32 i = 0; d && i < d->nrefusals; i++)
			dprov += d->refusals[i].evidence == OMCID_PEV_PROVISIONAL;
		sprov = s && s->fact_ev[OMCID_PF_KNOWN] == OMCID_PEV_PROVISIONAL;
		expect(d && d->nrefusals == 2 && dprov == 1 && d->nabsent == 1 &&
		       d->fact_ev[OMCID_PF_ABSENT] == OMCID_PEV_PROVISIONAL && s && s->nknown == 4 && sprov && s->policy_set,
		       "persona resolve R6: the library loads the provisional statements of an automatic device and of a stack with "
		       "their own evidence (no held twin: W1334 §5.5)");
	}
	expect(omcid_prof_on(&c.prof, OMCID_PF_REFUSALS, T_DEV(&c.prof)) && !omcid_prof_on(&c.prof, OMCID_PF_REFUSALS, T_DEV_HELD(&c.prof)) &&
	       omcid_test_why(&c.prof, T_DEV_HELD(&c.prof), OMCID_PF_REFUSALS) == OMCID_PW_PROVISIONAL &&
	       omcid_test_why(&c.prof, T_DEV_HELD(&c.prof), OMCID_PF_ABSENT) == OMCID_PW_PROVISIONAL &&
	       omcid_test_why(&c.prof, T_STK_HELD(&c.prof), OMCID_PF_KNOWN) == OMCID_PW_PROVISIONAL && omcid_prof_refusal(&c.prof, 300, OMCI_ACT_GET) &&
	       !omcid_prof_refusal(&c.prof, 301, OMCI_ACT_GET) && omcid_prof_known(&c.prof, 320) && omcid_prof_known(&c.prof, 999) &&
	       !omcid_prof_fixed(&c.prof, 311, OMCI_ACT_GET, 0, 0, &res, NULL),
	       "persona resolve R6: a base the identity chose and every stack apply the facts of evidence model | maker; a "
	       "provisional one is listed as held back, not in force");
	rv(&c, by_name, NULL);
	expect(c.prof.base == d && c.prof.base_by == OMCID_BASE_OWNER && !omcid_prof_on(&c.prof, OMCID_PF_REFUSALS, T_DEV_HELD(&c.prof)) &&
	       omcid_test_why(&c.prof, T_DEV_HELD(&c.prof), OMCID_PF_REFUSALS) == OMCID_PW_PROVISIONAL &&
	       omcid_test_why(&c.prof, T_DEV_HELD(&c.prof), OMCID_PF_ABSENT) == OMCID_PW_PROVISIONAL &&
	       omcid_prof_refusal(&c.prof, 300, OMCI_ACT_GET) && !omcid_prof_refusal(&c.prof, 301, OMCI_ACT_GET) &&
	       omcid_prof_known(&c.prof, 320) && !omcid_prof_fixed(&c.prof, 311, OMCI_ACT_GET, 0, 0, &res, NULL) &&
	       !omcid_prof_on(&c.prof, OMCID_PF_KNOWN, T_STK_HELD(&c.prof)),
	       "persona resolve R6: an automatic base the owner chose BY NAME applies what its identity applies — its provisional "
	       "facts held as by the identity (W1440 S1: one presentation; the pick is no consent); the stack's stay held");
	rv(&c, plus, NULL);
	l = &c.prof.rows[OMNG_PROW_SWITCH];
	expect(l->n == 5 && l->state[0] == OMCID_CS_APPLIED && l->state[1] == OMCID_CS_APPLIED && l->state[2] == OMCID_CS_SAME &&
	       l->why[2] == OMCID_RW_NOT_HELD && l->state[3] == OMCID_CS_UNUSED && l->why[3] == OMCID_RW_NOT_STATED &&
	       l->state[4] == OMCID_CS_REFUSED && l->why[4] == OMCID_RW_TWICE,
	       "persona resolve R6 rows: +LAYER.KIND applies a held fact; one that is not held is the same, one nobody states "
	       "unused, a fact named twice refused");
	expect(omcid_prof_refusal(&c.prof, 301, OMCI_ACT_GET) && omcid_prof_on(&c.prof, OMCID_PF_KNOWN, T_STK_HELD(&c.prof)) &&
	       omcid_prof_known(&c.prof, 256) && !omcid_prof_known(&c.prof, 999) &&
	       !omcid_prof_on(&c.prof, OMCID_PF_ABSENT, T_DEV_HELD(&c.prof)) && !omcid_prof_fixed(&c.prof, 311, OMCI_ACT_GET, 0, 0, &res, NULL),
	       "persona resolve R6 rows: the facts the rows name apply (the base's held refusal, the stack's held class set) — "
	       "the others stay held");
	rv(&c, minus, NULL);
	l = &c.prof.rows[OMNG_PROW_SWITCH];
	expect(l->n == 4 && l->state[0] == OMCID_CS_APPLIED && l->state[1] == OMCID_CS_APPLIED && l->state[2] == OMCID_CS_APPLIED &&
	       l->state[3] == OMCID_CS_SAME && omcid_test_why(&c.prof, T_DEV(&c.prof), OMCID_PF_FIXED) == OMCID_PW_ASIDE &&
	       !omcid_prof_fixed(&c.prof, 310, OMCI_ACT_GET, 0, 0, &res, NULL) && !omcid_test_pol_words(&c.prof.policy) &&
	       omcid_test_why(&c.prof, T_STK(&c.prof), OMCID_PF_POLICY) == OMCID_PW_ASIDE && omcid_test_why(&c.prof, T_DEV(&c.prof), OMCID_PF_POLICY) == OMCID_PW_ASIDE &&
	       omcid_prof_fixed(&c.prof, 330, OMCI_ACT_GET, 0, 0, &res, NULL) && res == 2,
	       "persona resolve R6 rows: -LAYER.KIND sets any fact aside (the base's fixed answers, both policies); a held fact "
	       "set aside is the same already; the stack's other facts stay");
	rv(&c, nostack, NULL);
	l = &c.prof.rows[OMNG_PROW_SWITCH];
	expect(l->n == 2 && l->state[0] == OMCID_CS_UNUSED && l->state[1] == OMCID_CS_UNUSED,
	       "persona resolve R6 rows: a row for a scope that is not in force (no stack, no base) is unused");
	/*@ the KINDs a switch may name are the kinds the document lists, and the cells' rows (ONE vocabulary: PROFILE_FACTS — W1334
	 * §5.6, part O3: the parsed row IS the kind) */
	{
		const char *w;
		u32 n = 0, kinds = 0, cells = 0;
		for (; (w = omng_prow_switch_word(n)); n++) {
			struct omng_prow r;
			char item[48];
			snprintf(item, sizeof item, "-family.%s", w);
			if (!omng_prow_parse(OMNG_PROW_SWITCH, item, &r, NULL, 0))
				continue;
			kinds += r.pick == OMNG_SW_KIND && str_eq(omcid_persona_fact_name(r.word), w);
			cells += r.pick == OMNG_SW_CELL && omcid_prof_row(w) >= 0;
		}
		expect(kinds == 9 && kinds + cells == n && omcid_prof_row("omcc") >= 0,
		       "persona resolve R6 rows: every KIND a switch names is a fact kind of the document — its row, the kind itself — "
		       "or a cell's row of the loop (omcc, the OMCC version)");
	}
	small_end();
}
OMCID_UTEST(t_persona_resolve_r6);

/* ================================================================================================ R7 */
static void t_persona_resolve_r7(void)
{
	static struct omcid_cfg a, b;
	static const struct rkv cred[] = { { "gpon.onu.nSerial", "PTIN0000A001" }, { "gpon.onu.omci_loid", "LOID1" },
					   { "gpon.onu.omci_lpwd", "PW1" }, { "gpon.onu.uvlan", "100" }, { "gpon.onu.tvlan", "10:20" },
					   { "gpon.onu.mgmt_vlan", "4000" }, { "gpon.onu.mc_vlan", "12" }, END };
	const struct omcid_library *lib = omcid_library_current();
	bool same = true;
	u32 never = 0;
	rv(&a, cred, NULL);
	for (u32 i = 0; i < lib->ndev; i++) {
		struct rkv u[ARRAY_LEN(cred) + 1];
		memcpy(u, cred, sizeof cred);
		u[ARRAY_LEN(cred) - 1] = (struct rkv){ "gpon.onu.persona", lib->p[i].name };
		u[ARRAY_LEN(cred)] = (struct rkv)END;
		rv(&b, u, NULL);
		same = same && b.prof.base == omcid_library_attach(&lib->p[i], NULL, 0) && !memcmp(b.id.cred, a.id.cred, sizeof a.id.cred) &&
		       !memcmp(b.id.cred_src, a.id.cred_src, sizeof a.id.cred_src) && str_eq(b.serial_prefix, a.serial_prefix) &&
		       str_eq(b.uvlan, a.uvlan) && str_eq(b.tvlan, a.tvlan) && str_eq(b.mgmt_vlan, a.mgmt_vlan) &&
		       str_eq(b.mc_vlan, a.mc_vlan) && !memcmp(&b.intent, &a.intent, sizeof a.intent) && b.intent_rc == a.intent_rc;
	}
	expect(same && lib->ndev >= 87 && a.id.cred_src[0] == OMCID_CRED_CONFIG,
	       "persona resolve R7: with every device of the library as the base the credentials (the serial's maker code, the "
	       "LOID pair) and the delivery (uvlan, tvlan, mgmt_vlan, mc_vlan: the local intent) are the configuration's own");
	for (u32 i = 0; i < PROFILE_FIELDS_N; i++) {
		const struct profile_field *f = &PROFILE_FIELDS[i];
		if (str_eq(f->pclass, "credential") || str_eq(f->pclass, "delivery") || str_eq(f->pclass, "hardware"))
			never += !f->lib_device && !f->lib_stack && !f->exported;
	}
	expect(never == 17, "persona resolve R7: no credential, delivery or hardware row of PROFILE_FIELDS names a library field or "
	       "is exported");
}
OMCID_UTEST(t_persona_resolve_r7);

/* ================================================================================================ the tester's configuration */
static void t_persona_resolve_notjones(void)
{
	/* PTIN / GR241AG, gpon.onu.persona fgw6, an ONT version typed (the report's values are the tester's: these are
	 * stand-ins of the same shape) */ /*@ TASKS #759 */
	static struct omcid_cfg c;
	static const struct rkv nj[] = { ID("PTIN", "GR241AG"), { "gpon.onu.ont_version", "3FE56557AAAA" },
					 { "gpon.onu.persona", "fgw6" }, END };
	static const struct rkv nj_row[] = { ID("PTIN", "GR241AG"), { "gpon.onu.ont_version", "3FE56557AAAA" },
					     { "gpon.onu.persona", "u_nj" }, { "gpon.u_nj", "profile" }, { "gpon.u_nj.base", "fgw6" },
					     { "gpon.u_nj.cell", "256.4=2" }, { "gpon.u_nj.answer", "65296.get=4" }, END };
	static const struct rkv sn[] = { { "nSerial", "PTIN0000A001" }, END };
	const struct omcid_persona *f = omcid_persona_find("fgw6");
	const struct me *g;
	rv(&c, nj, sn);
	expect(f && c.prof.base == f && c.prof.base_by == OMCID_BASE_OWNER && c.prof.idmatch == 0 && c.prof.shape_device &&
	       str_eq(c.tmpl, "persona:fgw6") && c.prof.family && str_eq(c.prof.family->name, "broadcom") &&
	       c.prof.unsupported == OMCID_UNSUP_SUCCESS && c.id.omcc == 134 && c.id.tm == 1,
	       "persona resolve notjones: base fgw6 by the owner's pick over a GR241AG identity — its template, its stack, its "
	       "answer rule, OMCC 134 and TM option 1 presented");
	if (!f || c.prof.base != f)
		return;
	/* what the OLT reads: the FGW6's MIB built under the profile, the identity applied as the daemon applies it */
	omcid_test_persona_set(NULL);
	omcid_profile_set(&c.prof);
	omcid_ident_set(&c.id);
	if (!omcid_test_cli_env_text(f->mib, f->mib_len, 160u)) {
		expect(false, "persona resolve notjones: the FGW6's MIB builds under the profile");
		omcid_ident_set(NULL);
		omcid_test_persona_set(NULL);
		return;
	}
	g = mib_me_find(omcid_test_cli_mib(), 256, 0);
	expect(g && !memcmp(g->data, "PTIN", 4) && !memcmp(g->data + 4, "3FE56557AAAA\0\0", 14) && g->data[26] == 1,
	       "persona resolve notjones: ONU-G as the OLT reads it — vendor PTIN, the owner's ONT version, TM option 1 (the base's)");
	g = mib_me_find(omcid_test_cli_mib(), 257, 0);
	expect(g && !memcmp(g->data, "GR241AG\0", 8), "persona resolve notjones: ONU2-G's equipment id is the owner's GR241AG (over "
	       "the base's sample GR141IG)");
	omcid_test_cli_env_end();
	/* a hand edit: one scalar and one answer row, each reaching the OLT-visible value it should */
	rv(&c, nj_row, sn);
	omcid_profile_set(&c.prof);
	omcid_ident_set(&c.id);
	if (omcid_test_cli_env_text(f->mib, f->mib_len, 160u)) {
		struct omci_msg r;
		u8 rsp[OMCI_FRAME_MAX], b[2];
		u8 prev = omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
		g = mib_me_find(omcid_test_cli_mib(), 256, 0);
		set_be16(b, 0x8000);
		expect(g && g->data[26] == 2 && omcid_prof_from(&c.prof, "tm_option") == OMCID_BY_PROFILE &&
		       xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), 0x7a01, OMCI_ACT_GET, 65296, 0, b, 2, rsp, &r) == 0 &&
		       r.content_len >= 1 && r.content[0] == OMCI_MR_UNKNOWN_ME,
		       "persona resolve notjones: a hand edit reaches the OLT — the TM option typed (2) is ONU-G's attribute 4, and the "
		       "answer row 65296.get=4 answers the OLT's Get of that class 4");
		(void)omcid_mib_origin(omcid_test_cli_mib(), prev);
		omcid_test_cli_env_end();
	}
	omcid_ident_set(NULL);
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_persona_resolve_notjones);

/* ================================================================================================ the export's fold */
/* THE ROUND TRIP'S OWN LIBRARY: the export's mechanism never rides on which models ship, nor on a shipped
 * model's kind (a shipped model that lands as rows fails the round trip until part O6b) — every kind of device it meets is
 * synthetic here: rt_text an automatic model with its own text (the synthetic library's text, RT_TMPL) and a policy of its own,
 * its family as a gateway's (a provisional answer fact, no maker code); rt_tab the same with an OEM table (the synthetic
 * library's synth_tables, beside RT_PATH), its own policy and a family stating provisional facts; rt_ans an automatic model
 * without a text (the module's template) whose family a maker code names; rt_own a model chosen by name alone, with a class entry of its own; rt_prov a
 * provisional text model with a match (chosen by name); rt_label a device of identity cells alone; synth_slot the synthetic
 * library's ROWS model (its rows document mib_rows/synth_slot.json beside RT_PATH: src/presets/test/compiled); rtfam a family a
 * maker code names, stating maker facts (answers, class set, refusals, policy) and provisional extended lengths; THE MIXED
 * FAMILIES (part O6b's second reader, F1: a family's held rows beside its confirmed rows of one ordered kind — no shipped family
 * has them, the loader and the compiler take them): rt_mix (its own fixed answer of class 65303 instance 3) under rtmix (the
 * reader's: a confirmed refusal and fixed answer FIRST, then held ones — the held fixed answer class-wide over the confirmed
 * instance's), rt_mix2 under rtmix2 (the held rows FIRST, of other classes: the fold keeps every answer and the order), rt_mix3
 * under rtmix3 (a held class-wide answer FIRST, then the confirmed instance's of the same class: the order kept, an answer
 * not), rt_mix4 under rtmix4 (a confirmed answer FIRST, then a held one of another class: every answer kept, the order not);
 * rt_alone, a model naming NO family, with a fixed answer of its own (part O6b commit 14: the export of such a model wrote no
 * fixed answer at all — the household model's case). Read through x_read (RT_PATH: this text, laid out as format 4; XDIR: the installed copy; anything else from the disk) */ /*@ W1334 part T29 */
#define RT_PATH "src/presets/test/compiled/<the round trip library>"
#define RT_TMPL "src/presets/test/lib_rows/persona/"
#define RT_NK "{'not_known': 'synthetic: nothing to settle'}"
#define RT_TABLES "'oem_tables': {'id': 'synth_tables', 'sha256': '687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f'}"
static const char RTLIB[] =
	"{'format': 4, 'devices': ["
	"{'name': 'rt_text', 'label': 'RT text', 'evidence': 'model', 'evidence_from': ['recording'], "
	"'match': [{'vendor_id': 'RTXT', 'equipment_id_prefix': 'RT-TEXT'}], 'family': 'rtbca', 'mib': 'synth_text.ini', "
	"'router_point': 11, 'policy': {'behaviours': ['ani_g_test_any_select']}, "
	"'cells': {'256.1': {'text': 'RTXT'}, '257.1': {'text': 'RT-TEXT-1'}, "
	"'256.2': {'text': 'RTVER1', 'inferred': 'synthetic: the release the recording shows'}, "
	"'256.4': {'per_unit': 'synthetic: each unit holds its own'}, '257.2': {'v': 160}, '7.0.1': {'text': 'RTSW-1'}}}, "
	"{'name': 'rt_tab', 'label': 'RT tables', 'evidence': 'model', 'evidence_from': ['firmware'], "
	"'match': [{'vendor_id': 'RTTB', 'equipment_id_prefix': 'RT-TAB'}], 'family': 'rtcig', 'mib': 'synth_text.ini', "
	"'router_point': 11, " RT_TABLES ", 'policy': {'absent_instance': '5'}, "
	"'cells': {'256.1': {'text': 'RTTB'}, '257.1': {'text': 'RT-TAB-1'}, '257.2': {'v': 160}}}, "
	"{'name': 'rt_ans', 'label': 'RT answers', 'evidence': 'model', 'evidence_from': ['recording'], "
	"'match': [{'vendor_id': 'RTZT', 'equipment_id_prefix': 'RT-ANS'}], 'family': 'rtzte', 'uni_type': 'pptp', "
	"'fixed_answers': [{'class': 65300, 'action': 'get', 'result': 0}], "
	"'cells': {'256.1': {'text': 'RTZT'}, '257.1': {'text': 'RT-ANS-1'}, '257.2': {'v': 162}, '7.0.1': {'text': 'RTSW-2'}}}, "
	"{'name': 'rt_own', 'label': 'RT own', 'evidence': 'model', 'evidence_from': ['firmware'], 'family': 'rtlq', "
	"'unsupported': 'refuse', 'dying_gasp': false, 'classes': [{'class': 347, 'absent': [15]}], "
	"'cells': {'256.1': {'text': 'RTOW'}, '257.1': {'text': 'RT-OWN'}}}, "
	"{'name': 'rt_prov', 'label': 'RT provisional', 'evidence': 'provisional', "
	"'match': [{'vendor_id': 'RTXT', 'equipment_id_prefix': 'RT-PROV'}], 'family': 'rtbca', 'mib': 'synth_text.ini', "
	"'router_point': 11, 'cells': {'256.1': {'text': 'RTXT'}, '257.1': {'text': 'RT-PROV-1'}}}, "
	"{'name': 'rt_label', 'label': 'RT label', 'evidence': 'provisional', 'family': 'rtfam', 'uni_type': 'pptp', "
	"'cells': {'256.1': {'text': 'RTLB'}, '257.1': {'text': 'RT-LABEL'}}}, "
	"{'name': 'synth_slot', 'label': 'Synthetic synth_slot', 'evidence': 'model', "
	"'match': [{'vendor_id': 'SYNS', 'equipment_id_prefix': 'SYNTH-SLOT'}], 'mib_rows': true, 'uni_type': 'veip', "
	"'cells': {'256.1': " RT_NK ", '256.2': " RT_NK ", '256.4': " RT_NK ", '257.1': " RT_NK ", '257.2': " RT_NK ", "
	"'7.0.1': " RT_NK ", '7.0.2': " RT_NK ", '7.0.3': " RT_NK ", '7.0.4': " RT_NK ", '7.1.1': " RT_NK ", "
	"'7.1.2': " RT_NK ", '7.1.3': " RT_NK ", '7.1.4': " RT_NK "}}, "
	"{'name': 'rt_mix', 'label': 'RT mix', 'evidence': 'model', 'evidence_from': ['recording'], "
	"'match': [{'vendor_id': 'RTMX', 'equipment_id_prefix': 'RT-MIX-1'}], 'family': 'rtmix', 'uni_type': 'pptp', "
	"'fixed_answers': [{'class': 65303, 'action': 'get', 'instance': 3, 'result': 0}], "
	"'cells': {'256.1': {'text': 'RTMX'}, '257.1': {'text': 'RT-MIX-1'}}}, "
	"{'name': 'rt_mix2', 'label': 'RT mix 2', 'evidence': 'model', 'evidence_from': ['recording'], "
	"'match': [{'vendor_id': 'RTMX', 'equipment_id_prefix': 'RT-MIX-2'}], 'family': 'rtmix2', 'uni_type': 'pptp', "
	"'cells': {'256.1': {'text': 'RTMX'}, '257.1': {'text': 'RT-MIX-2'}}}, "
	"{'name': 'rt_mix3', 'label': 'RT mix 3', 'evidence': 'model', 'evidence_from': ['recording'], "
	"'match': [{'vendor_id': 'RTMX', 'equipment_id_prefix': 'RT-MIX-3'}], 'family': 'rtmix3', 'uni_type': 'pptp', "
	"'cells': {'256.1': {'text': 'RTMX'}, '257.1': {'text': 'RT-MIX-3'}}}, "
	"{'name': 'rt_mix4', 'label': 'RT mix 4', 'evidence': 'model', 'evidence_from': ['recording'], "
	"'match': [{'vendor_id': 'RTMX', 'equipment_id_prefix': 'RT-MIX-4'}], 'family': 'rtmix4', 'uni_type': 'pptp', "
	"'cells': {'256.1': {'text': 'RTMX'}, '257.1': {'text': 'RT-MIX-4'}}}, "
	"{'name': 'rt_alone', 'label': 'RT alone', 'evidence': 'model', 'evidence_from': ['recording'], "
	"'match': [{'vendor_id': 'RTAL', 'equipment_id_prefix': 'RT-ALONE'}], 'uni_type': 'pptp', "
	"'fixed_answers': [{'class': 65311, 'action': 'get', 'instance': 2, 'result': 0}], "
	"'cells': {'256.1': {'text': 'RTAL'}, '257.1': {'text': 'RT-ALONE'}}}"
	"], 'families': ["
	"{'name': 'rtmix', 'label': 'RT mixed family', 'maker': 'RT', 'software': 'rt mix', "
	"'answers': {'v': 'strict', 'evidence': 'maker'}, "
	"'refusals': [{'class': 331, 'actions': ['get'], 'result': 3, 'evidence': 'maker'}, "
	"{'class': 332, 'actions': ['get'], 'result': 6, 'evidence': 'provisional'}], "
	"'fixed_answers': [{'class': 65302, 'action': 'get', 'instance': 3, 'result': 0, 'evidence': 'maker'}, "
	"{'class': 65302, 'action': 'get', 'result': 6, 'evidence': 'provisional'}]}, "
	"{'name': 'rtmix2', 'label': 'RT mixed family 2', 'maker': 'RT', 'software': 'rt mix 2', "
	"'answers': {'v': 'strict', 'evidence': 'maker'}, "
	"'refusals': [{'class': 334, 'actions': ['get'], 'result': 6, 'evidence': 'provisional'}, "
	"{'class': 335, 'actions': ['get'], 'result': 3, 'evidence': 'maker'}], "
	"'fixed_answers': [{'class': 65305, 'action': 'get', 'result': 6, 'evidence': 'provisional'}, "
	"{'class': 65306, 'action': 'get', 'instance': 3, 'result': 0, 'evidence': 'maker'}]}, "
	"{'name': 'rtmix3', 'label': 'RT mixed family 3', 'maker': 'RT', 'software': 'rt mix 3', "
	"'answers': {'v': 'strict', 'evidence': 'maker'}, "
	"'fixed_answers': [{'class': 65307, 'action': 'get', 'result': 6, 'evidence': 'provisional'}, "
	"{'class': 65307, 'action': 'get', 'instance': 3, 'result': 0, 'evidence': 'maker'}]}, "
	"{'name': 'rtmix4', 'label': 'RT mixed family 4', 'maker': 'RT', 'software': 'rt mix 4', "
	"'answers': {'v': 'strict', 'evidence': 'maker'}, "
	"'fixed_answers': [{'class': 65308, 'action': 'get', 'instance': 3, 'result': 0, 'evidence': 'maker'}, "
	"{'class': 65309, 'action': 'get', 'result': 6, 'evidence': 'provisional'}]}, "
	"{'name': 'rtbca', 'label': 'RT gateway family', 'maker': 'RT', 'software': 'rt gateway', "
	"'answers': {'v': 'strict', 'evidence': 'provisional'}, 'policy': {'v': {'unknown_class': '4'}, 'evidence': 'provisional'}}, "
	"{'name': 'rtcig', 'label': 'RT table family', 'maker': 'RT', 'software': 'rt tables', "
	"'answers': {'v': 'strict', 'evidence': 'provisional'}, 'policy': {'v': {'unknown_class': '4'}, 'evidence': 'provisional'}, "
	"'ext_lengths': {'v': [{'actions': ['create'], 'len': 3}], 'evidence': 'provisional'}, "
	"'known_classes': {'v': [11, 256, 257, 263, 347], 'evidence': 'provisional'}, "
	"'refusals': [{'class': 331, 'actions': ['get'], 'result': 3, 'evidence': 'provisional'}], "
	"'fixed_answers': [{'class': 65301, 'action': 'get', 'result': 0, 'evidence': 'provisional'}], "
	"'classes': [{'class': 347, 'absent': [15], 'evidence': 'provisional'}]}, "
	"{'name': 'rtzte', 'label': 'RT answer family', 'maker': 'RT', 'software': 'rt answers', 'maker_codes': ['RTZT'], "
	"'answers': {'v': 'strict', 'evidence': 'maker'}}, "
	"{'name': 'rtfam', 'label': 'RT stack', 'maker': 'RT', 'software': 'rt stack', 'maker_codes': ['RTFM'], "
	"'answers': {'v': 'strict', 'evidence': 'maker'}, 'known_classes': {'v': [11, 256, 257, 263], 'evidence': 'maker'}, "
	"'refusals': [{'class': 330, 'actions': ['get'], 'result': 3, 'evidence': 'maker'}], "
	"'policy': {'v': {'unknown_class': '4'}, 'evidence': 'maker'}, "
	"'ext_lengths': {'v': [{'actions': ['create'], 'len': 3}], 'evidence': 'maker'}, "
	"'cells': {'257.2': {'v': 164, 'evidence': 'maker'}}}, "
	"{'name': 'rtlq', 'label': 'RT own family', 'maker': 'RT', 'software': 'rt own'}"
	"], 'oem_tables': [{'id': 'synth_tables', 'sha256': '687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f', "
	"'label': 'Synthetic tables'}]}";

/*@ a memory directory of local profiles: one profile, x_<name>.json (ONE file: its template inline, W1334 part O6b) */
#define XDIR "XLOCAL/"
static char g_xjson[OMCID_LIB_LOCAL_TEXT_MAX], g_xname[40];
static long x_read(void *user, const char *path, char *buf, u32 cap)
{
	const char *t = NULL;
	size_t n;
	if (str_eq(path, RT_PATH)) {   /* (the round trip's library: its single quotes made double, laid out as format 4) */
		n = strlen(RTLIB);
		if (n >= cap)
			return -EFBIG;
		memcpy(buf, RTLIB, n + 1);
		for (char *q = buf; *q; q++)
			if (*q == '\'')
				*q = '"';
		return omcid_test_fmt4(buf, cap);
	}
	if (strncmp(path, XDIR, sizeof XDIR - 1))
		return omcid_test_lib_read(user, path, buf, cap);
	if (!strncmp(path + sizeof XDIR - 1, g_xname, strlen(g_xname)) && str_eq(path + sizeof XDIR - 1 + strlen(g_xname), ".json"))
		t = g_xjson;
	if (!t)
		return -ENOENT;
	n = strlen(t);
	if (n >= cap)
		return -EFBIG;
	memcpy(buf, t, n + 1);
	return (long)n;
}
static long x_list(void *user, const char *dir, char *names, u32 cap)
{
	int n;
	(void)user;
	if (!str_eq(dir, XDIR))
		return -ENOENT;
	n = snprintf(names, cap, "%s.json", g_xname);
	if (n < 0 || (u32)n + 1u > cap)
		return -EFBIG;
	return (long)n + 1;
}

/* THE ROUND TRIP'S LIBRARY through THE loader: RTLIB (RT_PATH, its templates RT_TMPL), with the installed copy of XDIR (local) or
 * without; rt_base makes it current again and checks it is the cached one (its inputs unchanged) */
static const struct omcid_library *g_rt_lib;
static const struct omcid_library *rt_load(bool local)
{
	return omcid_library_refresh(RT_PATH, RT_TMPL, local ? XDIR : NULL, x_read, local ? x_list : NULL, NULL);
}
static bool rt_base(void)
{
	const struct omcid_library *l = rt_load(false);
	if (!g_rt_lib)
		g_rt_lib = l;
	if (!l || !l->loaded || l != g_rt_lib) {
		SAY("  persona resolve export: the round trip's library: %s\n", l ? l->error : "none");
		expect(false, "persona resolve export: the round trip's own library is loaded and is the cached one again");
		SAY("  the round trip's library: %s\n", l ? l->error : "no memory");
		return false;
	}
	return true;
}

/* the export's `device` and `model` as a local profile file: {"format": 4, "device": {…}, "model": {…}} — its template and
 * rows inline as the export carries them (what the installer does: ONE file) */
static bool to_local(const char *exp)
{
	struct jv doc, dev, mod, nm;
	strbuf sb;
	if (!jv_strict(exp, (u32)strlen(exp), 16, true, &doc) || !jv_get(doc, "device", &dev) || !jv_get(dev, "name", &nm) ||
	    !jv_str(nm, g_xname, sizeof g_xname) || !jv_get(doc, "model", &mod))
		return false;
	sb_init(&sb, g_xjson, sizeof g_xjson);
	sb_puts(&sb, "{\"format\": 4, \"device\": ");
	sb_putn(&sb, dev.p, dev.n);
	sb_puts(&sb, ", \"model\": ");
	sb_putn(&sb, mod.p, mod.n);
	sb_putc(&sb, '}');
	return sb_ok(&sb);
}

/* g_xjson with model.rows_in_force replaced by rif (its JSON text) — the installed copy as another export would have written it */
static bool x_rif(const char *rif)
{
	static char t[OMCID_LIB_LOCAL_TEXT_MAX];
	struct jv doc, dev, mod, k, v;
	struct jit it;
	strbuf sb;
	bool first = true;
	if (!jv_strict(g_xjson, (u32)strlen(g_xjson), 16, true, &doc) || !jv_get(doc, "device", &dev) ||
	    !jv_get(doc, "model", &mod) || !jit_start(mod, &it))
		return false;
	sb_init(&sb, t, sizeof t);
	sb_puts(&sb, "{\"format\": 4, \"device\": ");
	sb_putn(&sb, dev.p, dev.n);
	sb_puts(&sb, ", \"model\": {");
	while (jit_next(&it, &k, &v)) {
		if (k.n == sizeof "\"rows_in_force\"" - 1 && !memcmp(k.p, "\"rows_in_force\"", k.n))
			continue;
		sb_puts(&sb, first ? "" : ", ");
		sb_putn(&sb, k.p, k.n);
		sb_puts(&sb, ": ");
		sb_putn(&sb, v.p, v.n);
		first = false;
	}
	sb_printf(&sb, ", \"rows_in_force\": %s}}", rif);
	if (!sb_ok(&sb))
		return false;
	memcpy(g_xjson, t, sb.len + 1u);
	return true;
}

/* the library document's entry of device `name` (parsed): true + *e */
static bool lib_entry(struct jv doc, const char *name, struct jv *e)
{
	char path[32], nm[48];
	for (u32 k = 0;; k++) {
		snprintf(path, sizeof path, "devices.%u", (unsigned)k);
		if (!jv_get(doc, path, e))
			return false;
		if (jv_get_str(*e, "name", nm, sizeof nm) && str_eq(nm, name))
			return true;
	}
}

/* an INSTALLED entry: what the module derives of it — installed, grade provisional, never automatic —
 * and nothing of what it HOLDS: no oem, evidence_from, lines, operators, router advice or cells */ /*@ W1189 §1.5, W1334 §5.6 */
static bool installed_bare(struct jv e)
{
	struct jv v;
	char g[16];
	bool b;
	return jv_get(e, "oem", &v) && jv_is_null(v) && jv_get(e, "evidence_from", &v) && jv_is_null(v) &&
	       jv_get_s64(e, "lines", -1) == 0 && jv_get(e, "operators", &v) && jv_is(v, '[') && jv_count(v) == 0 &&
	       jv_get(e, "cells", &v) && jv_is(v, '[') && jv_count(v) == 0 && jv_get(e, "router_advice", &v) && jv_bool(v, &b) &&
	       !b && jv_get(e, "auto", &v) && jv_bool(v, &b) && !b && jv_get(e, "installed", &v) && jv_bool(v, &b) && b &&
	       jv_get_str(e, "grade", g, sizeof g) && str_eq(g, "provisional") && jv_get(e, "service_point", &v) &&
	       jv_get(e, "instances.known", &v) && jv_get(e, "family", &v);
}

/*@ the library document's entry of the installed model g_xname in l: what the module derives of it, nothing of what it holds
 * (the document is its owner's: W1189 §1.5) */
static u32 g_local_seen, g_local_bare;
static void local_entry(const struct omcid_library *l)
{
	static char buf[131072];
	struct omcid_rbjson j;
	struct jv doc, e;
	bool ok;
	strbuf sb;
	sb_init(&sb, buf, sizeof buf);
	sb_putc(&sb, '{');
	omcid_profile_library_render(omcid_rbjson_init(&j, &sb, false), l);
	sb_putc(&sb, '}');
	ok = sb_ok(&sb) && jv_strict(buf, (u32)sb.len, 16, true, &doc) && lib_entry(doc, g_xname, &e);
	g_local_seen++;
	if (ok && installed_bare(e))
		g_local_bare++;
	else
		SAY("  persona resolve library: the installed entry of %s: %.400s\n", g_xname, ok ? e.p : "(not listed)");
}

/* WHAT THE OLT IS ANSWERED (part O6b's second reader, F1): every refusal and fixed answer of a, against b — the requests the
 * rows of either name (each refusal row's class and actions; each fixed answer's class and action at every instance and mask a
 * row names, one instance none names, and no mask). The number of requests answered otherwise (each SAID) */
struct rq { u16 cls, inst, mask; u8 act; bool any; };
static u32 rq_rows(const struct omcid_profile *p, struct rq *out, u32 n, u32 cap)
{
	for (u32 i = 0; i < p->nanswer && n < cap; i++)
		out[n++] = (struct rq){ p->answer[i].cls, p->answer[i].inst, p->answer[i].mask, omcid_profile_pact(p->answer[i].action),
					p->answer[i].any_inst != 0 };
	for (u32 l = 0; l < p->nlayer; l++)
		for (u32 i = 0; i < omcid_prof_layer(p, l)->nfixed && n < cap; i++) {
			const struct omcid_fixed_answer *f = &omcid_prof_layer(p, l)->fixed[i];
			out[n++] = (struct rq){ f->cls, f->inst, f->mask, f->action, f->any_inst };
		}
	return n;
}
static u32 answers_differ(const char *what, const struct omcid_profile *a, const struct omcid_profile *b)
{
	static struct rq r[4u * 3u * OMNG_PROW_MAX];
	u32 n = rq_rows(b, r, rq_rows(a, r, 0, ARRAY_LEN(r)), ARRAY_LEN(r)), bad = 0;
	for (u32 x = 0; x < 2u; x++) {
		const struct omcid_profile *p = x ? b : a;
		for (u32 l = 0; l < p->nlayer; l++)
			for (u32 i = 0; i < omcid_prof_layer(p, l)->nrefusals; i++)
				for (u8 act = 0; act < 32u; act++) {
					const struct omcid_refusal_row *ra, *rb;
					if (!(omcid_prof_layer(p, l)->refusals[i].actions >> act & 1u))
						continue;
					ra = omcid_prof_refusal(a, omcid_prof_layer(p, l)->refusals[i].cls, act);
					rb = omcid_prof_refusal(b, omcid_prof_layer(p, l)->refusals[i].cls, act);
					if (!ra != !rb || (ra && ra->result != rb->result)) {
						SAY("  persona resolve export (%s): the refusal of class %u %s: A %d, B %d\n", what,
						    (unsigned)omcid_prof_layer(p, l)->refusals[i].cls, omcid_asked_action_name(act),
						    ra ? ra->result : -99, rb ? rb->result : -99);
						bad++;
					}
				}
	}
	for (u32 i = 0; i < n; i++) {
		u16 free_inst = 0;
		bool seen = false;
		for (u32 k = 0; k < i && !seen; k++)   /* (each class and action once: at its first row) */
			seen = r[k].cls == r[i].cls && r[k].act == r[i].act;
		if (seen)
			continue;
		for (bool named = true; named; free_inst = (u16)(free_inst + named)) {
			named = false;
			for (u32 k = 0; k < n && !named; k++)
				named = r[k].cls == r[i].cls && r[k].act == r[i].act && !r[k].any && r[k].inst == free_inst;
		}
		for (u32 k = 0; k <= n; k++) {
			if (k < n && (r[k].cls != r[i].cls || r[k].act != r[i].act || r[k].any))
				continue;
			for (u32 j = 0; j <= n; j++) {
				u16 inst = k < n ? r[k].inst : free_inst, mask = j < n ? r[j].mask : 0u;
				u8 xa = 255, xb = 255;
				bool fa, fb;
				if (j < n && (r[j].cls != r[i].cls || r[j].act != r[i].act || !r[j].mask))
					continue;
				fa = omcid_prof_fixed(a, r[i].cls, r[i].act, inst, mask, &xa, NULL);
				fb = omcid_prof_fixed(b, r[i].cls, r[i].act, inst, mask, &xb, NULL);
				if (fa != fb || (fa && xa != xb)) {
					SAY("  persona resolve export (%s): the fixed answer of class %u %s instance %u mask %u: A %d, B %d\n", what,
					    (unsigned)r[i].cls, omcid_asked_action_name(r[i].act), (unsigned)inst, (unsigned)mask, fa ? xa : -1,
					    fb ? xb : -1);
					bad++;
				}
			}
		}
	}
	return bad;
}

/* THE EXPORT OF THE EXPORT (part O6b's second reader, F5): the installed copy b exports the device and the model a exported,
 * byte for byte (`based_on` and `changes` name what each was made from: b's base is the installed copy, and b has no changes) */
static bool export_again(const char *what, const char *exp, const struct omcid_cfg *b)
{
	static char exp2[262144];
	static const char *const MEMB[] = { "device", "model" };
	char w2[200] = "";
	struct jv d1, d2, m1, m2;
	strbuf s2;
	bool ok = true;
	sb_init(&s2, exp2, sizeof exp2);
	if (omcid_profile_export(b, &s2, w2, sizeof w2) != 0) {
		SAY("  persona resolve export (%s): the installed copy does not export: %s\n", what, w2);
		return false;
	}
	if (!jv_strict(exp, (u32)strlen(exp), 16, true, &d1) || !jv_strict(exp2, (u32)strlen(exp2), 16, true, &d2))
		return false;
	for (u32 i = 0; i < ARRAY_LEN(MEMB); i++) {
		u32 k = 0;
		if (!jv_get(d1, MEMB[i], &m1) || !jv_get(d2, MEMB[i], &m2))
			return false;
		if (m1.n == m2.n && !memcmp(m1.p, m2.p, m1.n))
			continue;
		while (k < m1.n && k < m2.n && m1.p[k] == m2.p[k])
			k++;
		SAY("  persona resolve export (%s): the installed copy's export: its %s differs at byte %u:\n    A: %.160s\n    B: %.160s\n",
		    what, MEMB[i], (unsigned)k, m1.p + (k > 60u ? k - 60u : 0u), m2.p + (k > 60u ? k - 60u : 0u));
		ok = false;
	}
	return ok;
}

static u32 g_keep_n, g_keep_rereg;   /* the round trips that chose the kept copy, and how many of them re-registered */ /*@ W1230 */
/*@ the fixpoint of ONE configuration (W1189 §5 T1, in the small): resolve -> export -> THE loader takes the export -> the
 * export's device installed as a local profile, the configuration reduced to its credentials + persona = that profile +
 * persona_fact = the export's stack rows -> resolve: the keys are the ones the export was made from */
static bool roundtrip(const char *what, const struct rkv *uci, const struct rkv *env)
{
	static struct omcid_cfg a, b;
	static char exp[262144], wrap[262144 + 64];
	const struct omcid_library *base = omcid_library_current(), *l;
	struct omcid_lib_local res;
	struct rkv u2[2];
	struct jv doc;
	strbuf sb;
	char why[200] = "", t[400];
	bool ok, same;
	rv(&a, uci, env);
	sb_init(&sb, exp, sizeof exp);
	if (omcid_profile_export(&a, &sb, why, sizeof why) != 0) {
		SAY("  persona resolve export (%s): refused: %s\n", what, why);
		return false;
	}
	/* THE loader takes it as an export document */
	snprintf(wrap, sizeof wrap, "{\"format\": 4, \"kind\": \"export\", %s", exp + 1);
	memset(&res, 0, sizeof res);
	ok = omcid_library_check_profile(base, NULL, wrap, (u32)strlen(wrap), &res);
	if (!ok) {
		SAY("  persona resolve export (%s): the loader refuses the export: %s\n  %.600s\n", what, res.error, exp);
		return false;
	}
	/* ... and as an installed local profile, the shipped entry not chosen any more */
	if (!to_local(exp))
		return false;
	l = rt_load(true);   /* (THE loader; the round trip's library current again below) */
	(void)rt_base();
	if (!l || !l->loaded || l->nlocal != 1 || !l->local[0].loaded) {
		SAY("  persona resolve export (%s): the local profile does not load: %s\n", what, l && l->nlocal ? l->local[0].error :
		    l ? l->error : "no memory");
		(void)rt_base();
		return false;
	}
	if (!jv_strict(exp, (u32)strlen(exp), 16, true, &doc))
		doc.n = 0;
	local_entry(l);
	/*@ (W1334 §5.6, part O6b: the owner's switches of the family are folded into the exported document — B is the installed copy
	 * by name, nothing else) */
	u2[0] = (struct rkv){ "gpon.onu.persona", g_xname };
	u2[1] = (struct rkv)END;
	ok = rt_load(true) == l;   /* the same files: the same library, current */
	rv(&b, u2, env);
	same = export_again(what, exp, &b);   /* (F5: under the installed copy's library) */
	(void)rt_base();
	ok = ok && b.prof.base && b.prof.base->local;
	same = str_eq(b.prof.key, a.prof.key) && str_eq(b.prof.model_key, a.prof.model_key) && same;
	same = !answers_differ(what, &a.prof, &b.prof) && same;   /* (F1: what the OLT is answered) */
	if (a.prof.base && a.prof.base->inst) {
		/* a rows model's case — the installed copy's rows IN FORCE are A's, class by
		 * class (its rows_in_force), whichever way A chose the model */ /*@ W1334 part O6b (the coordinator's ruling) */
		int la = omcid_prof_role(&a.prof, OMCID_PK_MODEL), lb = omcid_prof_role(&b.prof, OMCID_PK_MODEL);
		for (u8 e = 0; e < 2u; e++) {
			u8 ev = e ? OMCID_PEV_PROVISIONAL : OMCID_PEV_MODEL;
			bool ia = la >= 0 && omcid_prof_in(&a.prof, OMCID_PF_INSTANCES, (u32)la, ev);
			bool ib = lb >= 0 && b.prof.base && b.prof.base->inst && omcid_prof_in(&b.prof, OMCID_PF_INSTANCES, (u32)lb, ev);
			if (ia != ib) {
				SAY("  persona resolve export (%s): the %s rows are %s on A, %s on the installed copy\n", what,
				    e ? "provisional" : "model", ia ? "in force" : "not in force", ib ? "in force" : "not in force");
				same = false;
			}
		}
	}
	{
		/*@ W1334 part O6b (9) (W1429 N23 (a)): the export writes a cell AS THE MODEL STATES IT — B's statement of every cell row
		 * under the owner (its state and words: persona.cells[].model) is A's wherever A holds no owner's value and no switch
		 * names the row; an owner's value folded into the export carries no `inferred` */
		static const char *const ST[] = { "value", "per unit", "not known" };   /* (OMCID_CELL_*) */
		const struct profile_field *f;
		struct jv cells;
		bool hc = jv_get(doc, "model.cells", &cells) && jv_is(cells, '{');
		for (u32 i = 0; (f = omcid_prof_row_field(i)) != NULL; i++) {
			const struct omcid_prof_cell *x = &a.prof.cell[i], *y = &b.prof.cell[i];
			bool sw = false, own = x->own.store != OMCID_BY_MODULE && x->own.taken;
			if (!f->cell)
				continue;
			for (u32 ly = 0; ly < OMCID_LAYERS_MAX; ly++)
				sw = sw || a.prof.cell_sw[ly][i] != 0;
			if (own && hc) {
				struct jit ci;
				struct jv k, v, w;
				(void)jit_start(cells, &ci);
				while (jit_next(&ci, &k, &v))
					if (k.n == strlen(f->cell) + 2u && !memcmp(k.p + 1, f->cell, k.n - 2u) && jv_get(v, "inferred", &w)) {
						SAY("  persona resolve export (%s): the owner's %s folded into the export carries inferred\n", what,
						    f->id);
						same = false;
					}
			}
			if (own || sw)
				continue;
			if (!x->under != !y->under || (x->under && (x->under->state != y->under->state ||
								    !x->under->words != !y->under->words ||
								    (x->under->words && !str_eq(x->under->words, y->under->words))))) {
				SAY("  persona resolve export (%s): the model's statement of %s: %s%s on A, %s%s on B\n", what, f->id,
				    x->under ? ST[x->under->state % 3u] : "none", x->under && x->under->words ? " with words" : "",
				    y->under ? ST[y->under->state % 3u] : "none", y->under && y->under->words ? " with words" : "");
				same = false;
			}
		}
	}
	ok = ok && same;
	snprintf(t, sizeof t, "persona resolve export: %s — the export, installed as a local profile with the credentials alone, "
		 "resolves to the key it was made from", what);
	expect(ok, t);
	if (!ok)
		SAY("  key %s -> %s, model_key %s -> %s, base %s\n  %.1500s\n", a.prof.key, b.prof.key, a.prof.model_key, b.prof.model_key,
		    b.prof.base ? b.prof.base->name : "(none)", exp);
	/*@ CHOOSING THE INSTALLED COPY (W1334 §5.6 "Writers", part P1): the import's ONE write over the module's configuration —
	 * gpon.onu.persona = the local profile, every other option as it is. Does the reload re-register for it? The reload's own
	 * plan between a and that configuration — the same comparison a Save & Apply's reload makes */
	if (ok) {
		static struct omcid_cfg c3;
		static struct rkv u3[64];
		struct omcid_opts ao, bo;
		struct omcid_rl_plan pl;
		char *av[OMCID_CFG_ARGV_MAX + 1], rs[200];
		u32 n3 = 0;
		for (const struct rkv *q = uci; q && q->k && n3 + 2u < ARRAY_LEN(u3); q++)
			if (!str_eq(q->k, "gpon.onu.persona"))
				u3[n3++] = *q;
		u3[n3++] = (struct rkv){ "gpon.onu.persona", g_xname };
		u3[n3] = (struct rkv)END;
		(void)rt_load(true);
		rv(&c3, u3, env);
		av[0] = (char *)"omcid";
		for (int i = 0; i < a.argc; i++)
			av[i + 1] = (char *)a.argv[i];
		(void)omcid_opts_parse(&ao, a.argc + 1, av, NULL);
		for (int i = 0; i < c3.argc; i++)
			av[i + 1] = (char *)c3.argv[i];
		(void)omcid_opts_parse(&bo, c3.argc + 1, av, NULL);
		omcid_rl_plan(&pl, &a, &ao, &c3, &bo);
		omcid_rl_reasons(&pl, rs, sizeof rs);
		(void)rt_base();
		g_keep_n++;
		g_keep_rereg += pl.n != 0;
		SAY("  persona resolve keep: %s — choosing the kept copy: %s (re-registers for: %s; key %s)\n", what,
		    pl.n ? "RE-REGISTERS" : "no re-registration", rs, str_eq(c3.prof.key, a.prof.key) ? "equal" : "DIFFERS");
	}
	return ok;
}

/* THE EXPORT REFUSES BY NAME (part O6b's second reader, F1) a configuration whose copy would answer the OLT otherwise or be
 * another profile: refused, its words naming the cause (`words`), whole within the callers' 200 bytes. Exported (the check
 * off), the round trip shows what the copy answers */
static bool refused_by_name(const char *what, const struct rkv *uci, const struct rkv *env, const char *words)
{
	static struct omcid_cfg a;
	static char exp[262144];
	char why[200] = "", t[400];
	strbuf sb;
	bool ok;
	rv(&a, uci, env);
	sb_init(&sb, exp, sizeof exp);
	ok = omcid_profile_export(&a, &sb, why, sizeof why) != 0 && strstr(why, words) && strlen(why) < sizeof why - 1u;
	SAY("  persona resolve export (%s): %s: %s\n", what, ok ? "refused" : "NOT refused by name", why[0] ? why : "(exported)");
	if (!why[0])
		(void)roundtrip(what, uci, env);
	snprintf(t, sizeof t, "persona resolve export: %s — refused by name (\"%s\"), the words whole", what, words);
	expect(ok, t);
	return ok;
}

static void t_persona_resolve_export(void)
{
	/* every configuration on the round trip's OWN library (RTLIB above) — no shipped model is a fixture here */ /*@ W1334 part T29 */
	static const struct rkv sn_txt[] = { { "nSerial", "RTXT0000A001" }, END }, sn_tab[] = { { "nSerial", "RTTB0000C003" }, END };
	static const struct rkv sn_stk[] = { { "nSerial", "RTFM0000B002" }, END }, sn_ans[] = { { "nSerial", "RTZT0000D004" }, END };
	static const struct rkv sn_syn[] = { { "nSerial", "SYNS0000E005" }, END };
	static const struct rkv text_id[] = { ID("RTXT", "RT-TEXT-1"), END };
	static const struct rkv tab_id[] = { ID("RTTB", "RT-TAB-1"), END };
	static const struct rkv ans_id[] = { ID("RTZT", "RT-ANS-1"), END };
	static const struct rkv own[] = { { "gpon.onu.persona", "rt_own" }, END };
	static const struct rkv prov[] = { ID("RTXT", "RT-PROV-1"), { "gpon.onu.persona", "rt_prov" }, END };
	static const struct rkv label[] = { { "gpon.onu.persona", "rt_label" }, END };
	static const struct rkv stack_only[] = { ID("RTFM", "RT-NONE"), END };
	static const struct rkv nothing[] = { END };
	static const struct rkv rows_id[] = { ID("SYNS", "SYNTH-SLOT-1"), END };
	static const struct rkv rows_name[] = { { "gpon.onu.persona", "synth_slot" }, END };
	/* one row of each kind, a typed value of each label, over a template device */
	static const struct rkv fgw6_rows[] = { ID("RTXT", "RT-TEXT-1"), { "gpon.onu.ont_version", "OWNVERSION" },
						{ "gpon.onu.omcid_version", "OWNSW" }, { "gpon.onu.persona", "u_x" },
						{ "gpon.u_x", "profile" }, { "gpon.u_x.cell", "256.4=2 257.3=4660" }, { "gpon.u_x.class", "336=absent" }, { "gpon.u_x.attr", "278.3=rw 256.2=absent" }, { "gpon.u_x.answer", "257.get=6 65300.set.3=0" }, { "gpon.u_x.policy", "unknown_class=4 cp_type_any=off dying_gasp=off" }, END };
	static const struct rkv g010_rows[] = { ID("RTTB", "RT-TAB-1"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.class", "336=present 256=absent" }, { "gpon.u_t.attr", "263.2=r" }, { "gpon.u_t.policy", "absent_instance=default unsupported=refuse" }, { "gpon.u_t.fact", "+family.ext_lengths" }, END };
	static const struct rkv hw_rows[] = { ID("RTFM", "RT-NONE"), 
					      
					      { "gpon.onu.omcc_version", "162" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.class", "999=present" }, { "gpon.u_t.attr", "278.3=r" }, { "gpon.u_t.fact", "-family.refusals -family.policy" }, END };
	static const struct rkv veip[] = { { "gpon.onu.uni_type", "veip" }, { "gpon.onu.veip_layout", "prx126" },
					   { "gpon.onu.ip_hosts", "3" }, ID("ABCD", "MY-EQUIP"),
					   { "gpon.onu.ont_version", "V9" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "card_identity=all iop_mask=16" }, END };
	static const struct rkv named[] = { ID("RTZT", "RT-ANS-1"), { "gpon.onu.mib_file", "custom.ini" }, { "gpon.onu.pon_slot", "5" },
					    END };
	/*@ W1334 §5.6 R4 (part O4a): the owner's slot and IP hosts over a model's own text travel beside it; his port type that is not
	 * the text's leaves the text behind */
	static const struct rkv text_xf[] = { ID("RTTB", "RT-TAB-1"), { "gpon.onu.uni_type", "pptp" }, { "gpon.onu.pon_slot", "3" },
					      { "gpon.onu.ip_hosts", "4" }, END };
	static const struct rkv text_veip[] = { ID("RTXT", "RT-TEXT-1"), { "gpon.onu.uni_type", "veip" }, END };
	/* THE FOLD — every held statement of a family switched on (its provisional policy, class set,
	 * refusals, fixed answers, class entries and extended lengths: the model's own in the export), and every statement of a
	 * family set aside, its OMCC version among them (the model's leaves, and its own cell with the value in force) */ /*@ W1334 §5.6 (part O6b) */
	static const struct rkv fam_on[] = { ID("RTTB", "RT-TAB-1"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" },
					     { "gpon.u_t.fact", "+family.policy +family.known_classes +family.refusals "
					       "+family.fixed_answers +family.classes +family.ext_lengths" }, END };
	static const struct rkv fam_pol[] = { ID("RTXT", "RT-PROV-1"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" },
					      { "gpon.u_t.base", "rt_prov" }, { "gpon.u_t.fact", "+family.policy" }, END };
	static const struct rkv fam_off[] = { ID("RTFM", "RT-NONE"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" },
					      { "gpon.u_t.fact", "-family.known_classes -family.refusals -family.policy "
						"-family.ext_lengths -family.omcc" }, END };
	u32 ok = 0, n = 0;
	if (!rt_base())
		return;
#define RT(what, u, e) (n++, roundtrip(what, u, e))
	ok += RT("a text model by its identity", text_id, sn_txt);
	ok += RT("a text model with an OEM table, by its identity", tab_id, sn_tab);
	ok += RT("an answer model (no text) by its identity", ans_id, sn_ans);
	ok += RT("a model chosen by name alone, with a class entry of its own", own, sn_stk);
	ok += RT("a provisional text model by name", prov, sn_txt);
	ok += RT("a label device by name", label, sn_stk);
	ok += RT("a stack-only identity (a family by the serial's maker code)", stack_only, sn_stk);
	ok += RT("no device, no stack, nothing typed", nothing, NULL);
	ok += RT("a text model with typed label values and a row of each kind", fgw6_rows, sn_txt);
	ok += RT("a table model with rows, the owner's answer rule and a family fact switched on", g010_rows, sn_tab);
	ok += RT("a family with its facts set aside and rows over its facts", hw_rows, sn_stk);
	ok += RT("the module's VEIP template with its options and an identity typed", veip, NULL);
	ok += RT("an answer model under a named module template", named, sn_ans);
	ok += RT("a table model with the owner's slot and IP hosts over its own text", text_xf, sn_tab);
	ok += RT("a text model with the owner's VEIP over its PPTP text", text_veip, sn_txt);
	ok += RT("a ROWS model by its identity", rows_id, sn_syn);
	ok += RT("a ROWS model by name", rows_name, sn_syn);
	ok += RT("a family's held statements of every kind switched on", fam_on, sn_tab);
	ok += RT("a family's statements of every kind set aside, its OMCC version among them", fam_off, sn_stk);
	ok += RT("a family's held policy switched on under a model that states none", fam_pol, sn_txt);
	{
		/* part O6b's second reader, F1: THE MIXED FAMILIES (RTLIB above) — the fold keeps the copy this profile (the control:
		 * nothing switched; rtmix2: the held rows first, other classes; an owner's row at the device's own row's rank), or
		 * the export refuses by name (rtmix: a confirmed row first — the order moves, and a held class-wide answer would
		 * answer before the confirmed instance's; rtmix3: the order kept, that answer not; rtmix4: every answer kept, the
		 * order not; an owner's class-wide row the device's own instance row would outrank in the copy) */
#define MIXU(eq, ...) { ID("RTMX", eq), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, __VA_ARGS__, END }
		static const struct rkv sn_mix[] = { { "nSerial", "RTMX0000F006" }, END };
		static const struct rkv mix_id[] = { ID("RTMX", "RT-MIX-1"), END };
		static const struct rkv mix_on[] = MIXU("RT-MIX-1", { "gpon.u_t.fact", "+family.refusals +family.fixed_answers" });
		static const struct rkv mix_fix[] = MIXU("RT-MIX-1", { "gpon.u_t.fact", "+family.fixed_answers" });
		static const struct rkv mix_ref[] = MIXU("RT-MIX-1", { "gpon.u_t.fact", "+family.refusals" });
		static const struct rkv mix2_on[] = MIXU("RT-MIX-2", { "gpon.u_t.fact", "+family.refusals +family.fixed_answers" });
		static const struct rkv mix3_fix[] = MIXU("RT-MIX-3", { "gpon.u_t.fact", "+family.fixed_answers" });
		static const struct rkv mix4_fix[] = MIXU("RT-MIX-4", { "gpon.u_t.fact", "+family.fixed_answers" });
		static const struct rkv own_over[] = MIXU("RT-MIX-1", { "gpon.u_t.answer", "65303.get=5" });
		static const struct rkv own_same[] = MIXU("RT-MIX-1", { "gpon.u_t.answer", "65303.get.3=5 65304.get=1" });
#undef MIXU
		const char *const FAM = "held fixed answers switched on", *const REF = "held refusals switched on";
		ok += RT("the mixed family's model by its identity, nothing switched", mix_id, sn_mix);
		ok += RT("a mixed family whose held rows come first, of other classes, switched on", mix2_on, sn_mix);
		ok += RT("an owner's answer row naming the instance the device's own row names", own_same, sn_mix);
		{
			static const struct rkv alone[] = { ID("RTAL", "RT-ALONE"), { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" },
							    { "gpon.u_t.answer", "65312.get=1 65311.get.4=5" }, END };
			ok += RT("a model naming no family, with the owner's answer rows beside its own fixed answer", alone, NULL);
		}
		(void)refused_by_name("the mixed family's held refusals and fixed answers switched on", mix_on, sn_mix, FAM);
		(void)refused_by_name("the mixed family's held fixed answers switched on", mix_fix, sn_mix, FAM);
		(void)refused_by_name("the mixed family's held refusals switched on", mix_ref, sn_mix, REF);
		(void)refused_by_name("a mixed family's held class-wide answer before its confirmed instance answer, switched on",
				      mix3_fix, sn_mix, FAM);
		(void)refused_by_name("a mixed family's held answer after its confirmed one of another class, switched on", mix4_fix,
				      sn_mix, "would come before its confirmed ones in the copy");
		(void)refused_by_name("an owner's class-wide answer row over the device's own instance row", own_over, sn_mix,
				      "the profile's answer rows would lose their place");
	}
#undef RT
	{
		/*@ W1334 part O6b (d); W1440 S1: the AUTOMATIC rows model picked by name is the same profile as the model chosen by its
		 * identity — its provisional rows held both ways, its own rows in force both ways, one key (the synthetic document is
		 * MIXED: one row of evidence model beside provisional ones) */
		static struct omcid_cfg ci, cn;
		int li, ln;
		bool pi, pn, mi, mn;
		rv(&ci, rows_id, sn_syn);
		rv(&cn, rows_name, sn_syn);
		li = omcid_prof_role(&ci.prof, OMCID_PK_MODEL);
		ln = omcid_prof_role(&cn.prof, OMCID_PK_MODEL);
		pi = li >= 0 && omcid_prof_in(&ci.prof, OMCID_PF_INSTANCES, (u32)li, OMCID_PEV_PROVISIONAL);
		pn = ln >= 0 && omcid_prof_in(&cn.prof, OMCID_PF_INSTANCES, (u32)ln, OMCID_PEV_PROVISIONAL);
		mi = li >= 0 && omcid_prof_in(&ci.prof, OMCID_PF_INSTANCES, (u32)li, OMCID_PEV_MODEL);
		mn = ln >= 0 && omcid_prof_in(&cn.prof, OMCID_PF_INSTANCES, (u32)ln, OMCID_PEV_MODEL);
		expect(ci.prof.base && ci.prof.base == cn.prof.base && ci.prof.base->inst && !pi && !pn && mi && mn &&
		       str_eq(ci.prof.model_key, cn.prof.model_key),
		       "persona resolve export: the automatic rows model picked by name is the profile its identity gives — its "
		       "provisional rows held, its model rows in force, one model_key (only the typed identity's label rows differ; a "
		       "mixed document; W1440 S1)");
		if (!str_eq(ci.prof.model_key, cn.prof.model_key) || pn)
			SAY("  persona resolve export: by identity model_key %s prov %d, by name model_key %s prov %d\n", ci.prof.model_key,
			    pi, cn.prof.model_key, pn);
		(void)rt_base();
	}
	{
		/*@ W1334 part O6b (9), W1429 C2: rows the installed copy's rows_in_force leaves out are NOT IN THE PROFILE (R6 (A)) — the
		 * owner's +model.instances / -model.instances over them changes nothing and says so ("it changes nothing"), never "it
		 * applies already"; over the mixed document's ["model"] the - still sets the model's rows aside and the + brings no
		 * provisional row in. The installed copy is the export of the SYNTHETIC mixed rows model chosen by its identity */
		static struct omcid_cfg cx, cs;
		static char xb[262144];
		static const struct { const char *rif, *sw; u8 state, why; bool mod_in, prov_in; } C2[] = {
			{ "[]", "+model.instances", OMCID_CS_SAME, OMCID_RW_NO_EFFECT, false, false },
			{ "[]", "-model.instances", OMCID_CS_SAME, OMCID_RW_NO_EFFECT, false, false },
			{ "[\"model\"]", "+model.instances", OMCID_CS_SAME, OMCID_RW_NO_EFFECT, true, false },
			{ "[\"model\"]", "-model.instances", OMCID_CS_APPLIED, OMCID_RW_NONE, false, false },
		};
		strbuf sb;
		char why[200] = "";
		u32 good = 0;
		bool held_ok = false;
		rv(&cx, rows_id, sn_syn);
		sb_init(&sb, xb, sizeof xb);
		if (omcid_profile_export(&cx, &sb, why, sizeof why) == 0 && to_local(xb))
			for (u32 i = 0; i < ARRAY_LEN(C2); i++) {
				struct rkv u[] = { { "gpon.onu.persona", "u_s" }, { "gpon.u_s", "profile" }, { "gpon.u_s.base", g_xname },
						   { "gpon.u_s.fact", C2[i].sw }, END };
				const struct omcid_prof_rows *r = &cs.prof.rows[OMNG_PROW_SWITCH];
				int lm;
				bool mi, pi;
				if (!x_rif(C2[i].rif) || !rt_load(true))
					break;
				rv(&cs, u, sn_syn);
				lm = omcid_prof_role(&cs.prof, OMCID_PK_MODEL);
				mi = lm >= 0 && omcid_prof_in(&cs.prof, OMCID_PF_INSTANCES, (u32)lm, OMCID_PEV_MODEL);
				pi = lm >= 0 && omcid_prof_in(&cs.prof, OMCID_PF_INSTANCES, (u32)lm, OMCID_PEV_PROVISIONAL);
				if (cs.prof.base && cs.prof.base->local && r->n == 1u && r->state[0] == C2[i].state &&
				    r->why[0] == C2[i].why && mi == C2[i].mod_in && pi == C2[i].prov_in)
					good++;
				else
					SAY("  persona resolve export: rows_in_force %s, %s: base %s, verdict %u/%u (%s), model rows %s, "
					    "provisional rows %s\n", C2[i].rif, C2[i].sw, cs.prof.base ? cs.prof.base->name : "(none)",
					    (unsigned)r->state[0], (unsigned)r->why[0],
					    omcid_profile_row_why(r->why[0]) ? omcid_profile_row_why(r->why[0]) : "-",
					    mi ? "in force" : "not in force", pi ? "in force" : "not in force");
				(void)rt_base();
			}
		else
			SAY("  persona resolve export: the mixed rows model's export: %s\n", why[0] ? why : "not installable");
		{
			/*@ W1429 C1: base.instances.held is R6's hold alone — the installed copy chosen by name with rows_in_force [] holds
			 * nothing: its rows are not in the profile ("not in force where the profile was exported"), never "held" */
			static char db[131072];
			struct rkv u[] = { { "gpon.onu.persona", g_xname }, END };
			struct omcid_rbjson j;
			struct omcid_opts o;
			struct jv d, v;
			char *av[OMCID_CFG_ARGV_MAX + 1];
			bool b = true;
			if (x_rif("[]") && rt_load(true)) {
				rv(&cs, u, sn_syn);
				av[0] = (char *)"omcid";
				for (int i = 0; i < cs.argc; i++)
					av[i + 1] = (char *)cs.argv[i];
				(void)omcid_opts_parse(&o, cs.argc + 1, av, NULL);
				sb_init(&sb, db, sizeof db);
				sb_putc(&sb, '{');
				omcid_profile_render(omcid_rbjson_init(&j, &sb, false), &cs, &o);
				sb_putc(&sb, '}');
				held_ok = sb_ok(&sb) && cs.prof.base && cs.prof.base->local &&
					  jv_get(jv_at(db, db + sb.len), "persona.base.instances.held", &v) && jv_bool(v, &b) && !b &&
					  jv_get(jv_at(db, db + sb.len), "persona.base.instances.known", &d) && strstr(db, "not in force where "
					  "the profile was exported");
			}
			(void)rt_base();
		}
		(void)rt_base();
		expect(good == ARRAY_LEN(C2), "persona resolve export: an owner's switch over rows the installed copy's rows_in_force "
		       "leaves out changes nothing and says so (+ and - over [], + over the mixed document's [\"model\"]); its - "
		       "over [\"model\"] still sets the model's rows aside");
		expect(held_ok, "persona resolve export: an installed copy whose rows_in_force names none of its rows holds nothing — "
		       "base.instances.held reads the hold alone; its rows are not in force where the profile was exported");
	}
	expect(ok == n, "persona resolve export: every configuration above round-trips — a ROWS model's too (W1334 part O6b: the "
	       "export carries its rows inline, and the installed copy's rows are read for the persona in force)");
	/* choosing the kept copy — the installed export with the import plan's writes —
	 * re-registers for none of them: the profile is the same, and a template device's own template is compared by its text */ /*@ W1230 (OMCID-FIX(own template by its text)) */
	expect(g_keep_n == ok && g_keep_rereg == 0, "persona resolve keep: choosing the kept copy of the profile in force re-registers "
	       "for no configuration above (a template device's own template under another name is the same template)");
	expect(g_local_seen == n && g_local_bare == n,
	       "persona resolve library: a local profile's entry lists its name and its label only — no stack, no template flag, "
	       "no label value, no advice (what it holds is its owner's)");
	/* the document's members, and what it never carries */
	{
		static struct omcid_cfg c;
		static char exp[262144];
		static const struct rkv cred[] = { ID("RTXT", "RT-TEXT-1"), { "gpon.onu.nSerial", "RTXT12345678" },
						   { "gpon.onu.omci_loid", "SECRETLOID" }, { "gpon.onu.omci_lpwd", "SECRETPW" },
						   { "gpon.onu.uvlan", "100" }, { "gpon.onu.ont_version", "OWNVERSION" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "unknown_class=4" }, { "gpon.u_t.fact", "+family.answers -family.policy" }, END };
		struct jv doc, v;
		strbuf sb;
		char why[160] = "", t[64];
		rv(&c, cred, NULL);
		sb_init(&sb, exp, sizeof exp);
		expect(omcid_profile_export(&c, &sb, why, sizeof why) == 0 && jv_strict(exp, (u32)sb.len, 16, true, &doc) &&
		       jv_count(doc) == 4 && jv_get(doc, "device", &v) && jv_get(doc, "model", &v) && jv_get(doc, "based_on", &v) &&
		       jv_get(doc, "changes", &v),
		       "persona resolve export: one JSON object of exactly four members — device, model, based_on, changes (library "
		       "format 4: the device's entry and its model; the family's switches folded into the model, W1334 part O6b)");
		expect(jv_get_str(doc, "device.name", t, sizeof t) && str_eq(t, "x_rt_text") && jv_get_str(doc, "device.evidence", t, sizeof t) &&
		       str_eq(t, "provisional") && jv_get_str(doc, "model.family", t, sizeof t) && str_eq(t, "rtbca") &&
		       jv_get_str(doc, "device.model", t, sizeof t) && str_eq(t, "x_rt_text") && jv_get_str(doc, "model.id", t, sizeof t) &&
		       str_eq(t, "x_rt_text") &&
		       jv_get_str(doc, "based_on.name", t, sizeof t) && str_eq(t, "rt_text") && jv_get_str(doc, "based_on.key", t, sizeof t) &&
		       str_eq(t, c.prof.base_key) && jv_get(doc, "model.mib_text", &v) && !jv_get(doc, "model.mib", &v) &&
		       strstr(exp, "\"256.2\":{\"text\":\"OWNVERSION\"}") && !strstr(exp, "\"label_values\""),
		       "persona resolve export: the device is named x_<base>, provisional, naming its model x_<base>; the model with "
		       "its family, its template inline (mib_text) and the cells in force; based_on names the base and its key");
		expect(strstr(exp, "{\"field\":\"ont_version\",\"from\":\"RTVER1\",\"to\":\"OWNVERSION\"}") &&
		       strstr(exp, "{\"field\":\"policy\",\"row\":\"unknown_class=4\"}") && !strstr(exp, "stack_rows") &&
		       !strstr(exp, "12345678") && !strstr(exp, "SECRET") && !strstr(exp, "uvlan") && !strstr(exp, "\"lines\":[") &&
		       !strstr(exp, "_src\"") && !strstr(exp, "\"match\""),
		       "persona resolve export: changes list each applied change (a scalar's from / to, a row); no credential, no "
		       "delivery value, no provenance, no match list — and no switch of the family travels as a row");
	}
	/* the export writes the software versions in force as the model's CELLS (7.I.1, no flags): the model's
	 * own (the answer model's release), then the owner's own typed versions (image 1 only when it has its own) */ /*@ W1382 (W1334 §5.5) */
	{
		static struct omcid_cfg c;
		static char exp[262144];
		static const struct rkv f601_sw[] = { ID("RTZT", "RT-ANS-1"), END };
		static const struct rkv f601_sw_own[] = { ID("RTZT", "RT-ANS-1"), { "gpon.onu.omcid_version", "OWN-A" },
						       { "gpon.onu.omcid_version2", "OWN-B" }, END };
		strbuf sb;
		char why[160] = "";
		rv(&c, f601_sw, sn_ans);
		sb_init(&sb, exp, sizeof exp);
		expect(c.prof.base && str_eq(c.prof.base->name, "rt_ans") && omcid_profile_export(&c, &sb, why, sizeof why) == 0 &&
		       strstr(exp, "\"7.0.1\":{\"text\":\"RTSW-2\"}") && !strstr(exp, "\"7.1.1\"") &&
		       !strstr(exp, "\"7.0.2\"") && !strstr(exp, "\"sw_images\""),
		       "persona resolve export: the software version in force is exported as its cell, no flags; image 1 takes "
		       "image 0's, so it is not written");
		rv(&c, f601_sw_own, sn_ans);
		sb_init(&sb, exp, sizeof exp);
		expect(omcid_profile_export(&c, &sb, why, sizeof why) == 0 &&
		       strstr(exp, "\"7.0.1\":{\"text\":\"OWN-A\"},\"7.1.1\":{\"text\":\"OWN-B\"}") && !strstr(exp, "\"sw_images\""),
		       "persona resolve export: the owner's typed software versions are the ones exported, both images");
	}
	/* the owner's OMCC version EQUAL to the one the profile presents
	 * (the answer model's 0xA2) is still his change — omcid RUNS the owner's, a profile's is presented only — so the export carries
	 * it and the copy runs 162 too; an owner's 160 equal to a profile's 160 changes nothing (the module runs 160 anyway).
	 * ONE JUDGE — the cell loop's `same` (persona.cells[]) says it, and owner.json's change and the export read it:
	 * a state each (the owner's version = the layers' = 160 · = the layers' and not 160 · not the layers' · none) */ /*@ W1327 (the user's rule: the owner's value wins and survives); W1432 §4.2 */
	{
		static struct omcid_cfg c;
		static char exp[262144];
		static const struct rkv f601_omcc[] = { ID("RTZT", "RT-ANS-1"), { "gpon.onu.omcc_version", "162" }, END };
		static const struct rkv f601_other[] = { ID("RTZT", "RT-ANS-1"), { "gpon.onu.omcc_version", "130" }, END };
		static const struct rkv f601_none[] = { ID("RTZT", "RT-ANS-1"), END };
		static const struct rkv g010_omcc[] = { ID("RTTB", "RT-TAB-1"), { "gpon.onu.omcc_version", "160" }, END };
		const int om = omcid_prof_row("omcc");
		const struct omcid_prof_cell *r;
		strbuf sb;
		char why[160] = "";
		rv(&c, f601_omcc, sn_ans);
		r = &c.prof.cell[om];
		expect(c.prof.base && str_eq(c.prof.base->name, "rt_ans") && omcid_test_cnum(c.prof.base, "257.2") == 162 &&
		       r->from == OMCID_BY_UNIT && r->under && r->under->state == OMCID_CELL_VALUE && r->under->bytes[0] == 162 &&
		       r->same == GK_CMP_DIFFERS && str_eq(shape_state(&c, "gpon.onu.omcc_version"), "applied"),
		       "persona precedence: the owner's OMCC version equal to the model's 162 is NOT `same` — the module runs it, and would "
		       "run 160 without it — and owner.json says applied: one judge");
		sb_init(&sb, exp, sizeof exp);
		expect(omcid_profile_export(&c, &sb, why, sizeof why) == 0 && strstr(exp, "{\"field\":\"omcc\",\"from\":\"162\",\"to\":\"162\"}"),
		       "persona precedence: the owner's OMCC version equal to the profile's presented one is still exported as his change "
		       "(omcid runs it)");
		if (!strstr(exp, "\"field\":\"omcc\""))
			SAY("  %.600s\n", exp);
		rv(&c, f601_other, sn_ans);
		r = &c.prof.cell[om];
		expect(r->from == OMCID_BY_UNIT && r->under && r->under->bytes[0] == 162 && r->same == GK_CMP_DIFFERS &&
		       str_eq(shape_state(&c, "gpon.onu.omcc_version"), "applied"),
		       "persona precedence: ... his 130 over the model's 162: not `same`, applied");
		rv(&c, f601_none, sn_ans);
		r = &c.prof.cell[om];
		expect(r->from == OMCID_BY_MODEL && !r->own.taken && r->same == GK_CMP_NONE && !shape_state(&c, "gpon.onu.omcc_version")[0],
		       "persona precedence: ... no owner's version: `same` none, no owner.json row, the model's 162 in force");
		rv(&c, g010_omcc, sn_tab);
		r = &c.prof.cell[om];
		expect(c.prof.base && str_eq(c.prof.base->name, "rt_tab") && r->under && r->under->bytes[0] == 160 &&
		       r->same == GK_CMP_SAME && str_eq(shape_state(&c, "gpon.onu.omcc_version"), "same"),
		       "persona precedence: ... his 160 over the model's 160: `same` (removing it changes neither what the OLT reads nor "
		       "what the module runs), owner.json same");
		sb_init(&sb, exp, sizeof exp);
		expect(omcid_profile_export(&c, &sb, why, sizeof why) == 0 && !strstr(exp, "\"field\":\"omcc\""),
		       "persona precedence: ... and an owner's 160 equal to the profile's 160 is no change (the module runs 160 anyway)");
	}
	/* what cannot be exported is refused, nothing usable written */
	{
		static struct omcid_cfg c;
		static char exp[4096];
		strbuf sb;
		char why[160] = "";
		omcid_cfg_resolve(&c, OMCID_OPT_P, NULL);
		sb_init(&sb, exp, sizeof exp);
		expect(omcid_profile_export(&c, &sb, why, sizeof why) == -1 && strstr(why, "command line"),
		       "persona resolve export: a start from the command line has no configuration to export (refused, said)");
	}
	omcid_test_lib_sweep();   /* (the tests' library current again; the round trip's freed) */
}
OMCID_UTEST(t_persona_resolve_export);

/* ======================================================================== the shape-bound facts under every evidence */
/*@ W1334 part O6f: the base's sinks and router point are facts of its OWN TEXT — off it (the owner's VEIP or PPTP where the text is
 * not that port type's, a template he names) they are in force under NO evidence: a confirmed model's, a provisional one's (the
 * GR241 / GR141DG: a sink on the VEIP; the D-Link: a router point), an installed copy's (a local profile is provisional). Every
 * shipped device stating either, by name, each shape: on its text both apply; off it neither, the why "shape" on the layer's
 * slot that held them, the export carries neither and THE loader takes it. Under the module's VEIP template the PTIN OLT's ext-VLAN
 * on the VEIP (#597: Create 171 assoc 10 -> 0x0101) is the module's to drive — its three default rows laid (a sink stores it bare) */
static u32 sb_veip_driven(struct omcid_cfg *c)
{
	static u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u8 cr[3] = { 10, 0x01, 0x01 };
	u32 n = 0;
	omcid_profile_set(&c->prof);
	omcid_ident_set(&c->id);
	if (!omcid_test_cli_env_omcc("mibs/data_1v_8q.ini", 160u)) {
		omcid_ident_set(NULL);
		return 0;
	}
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	if (xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), 0x216e, OMCI_ACT_CREATE, 171, 0x0006, cr, 3, rsp, &r) == 0 &&
	    r.content[0] == 0)
		n = omcid_ev_olt_rows(0x0006, NULL, 0);
	omcid_test_cli_env_end();
	omcid_ident_set(NULL);
	return n;
}

/* THE loader takes the export exp as the installer lays it (to_local's one file), checked against lib; *err its reason */
static bool sb_loads(const struct omcid_library *lib, const char *exp, const char **err)
{
	static char doc[OMCID_LIB_LOCAL_TEXT_MAX];
	static struct omcid_lib_local res;
	struct jv d, dev, mod;
	strbuf sb;
	*err = "the export does not parse";
	if (!jv_strict(exp, (u32)strlen(exp), 16, true, &d) || !jv_get(d, "device", &dev) || !jv_get(d, "model", &mod))
		return false;
	sb_init(&sb, doc, sizeof doc);
	sb_puts(&sb, "{\"format\": 4, \"device\": ");
	sb_putn(&sb, dev.p, dev.n);
	sb_puts(&sb, ", \"model\": ");
	sb_putn(&sb, mod.p, mod.n);
	sb_putc(&sb, '}');
	memset(&res, 0, sizeof res);
	if (!sb_ok(&sb) || !omcid_library_check_profile(lib, NULL, doc, (u32)sb.len, &res)) {
		*err = res.error[0] ? res.error : "too large";
		return false;
	}
	*err = "-";
	return true;
}

/* the shape-bound facts of the profile in force: every sink of d a store-only class, its router point the one in force */
static bool sb_on(const struct omcid_persona *d)
{
	for (u32 i = 0; i < d->nsink; i++)
		if (!omcid_persona_sink(d->sink[i]))
			return false;
	return omcid_persona_router() == d->router_cls;
}
static bool sb_off(const struct omcid_profile *p, const struct omcid_persona *d)
{
	for (u32 i = 0; i < d->nsink; i++)
		if (omcid_persona_sink(d->sink[i]))
			return false;
	static const u8 SBF[2] = { OMCID_PF_SINK, OMCID_PF_ROUTER };
	for (u32 i = 0; i < 2u; i++) {
		bool st = SBF[i] == OMCID_PF_SINK ? d->nsink != 0 : d->router_cls != 0;
		u32 sl = omcid_test_slot(p, OMCID_PK_MODEL, d->evidence == OMCID_PEV_PROVISIONAL);   /* (the slot that held it) */
		if (st && (omcid_prof_model_on(p, SBF[i]) || omcid_test_why(p, sl, SBF[i]) != OMCID_PW_SHAPE))
			return false;
	}
	return omcid_persona_router() == 0;
}

static void t_persona_resolve_shape_slots(void)
{
	static struct omcid_cfg c;
	static char exp[262144];
	static const char *const SH[] = { "veip", "pptp", "data_1g_8q_us1280_ds512.ini" };   /* (a port type, or a named template) */
	const struct omcid_library *lib = omcid_test_library();
	u32 ndev = 0, nprov = 0, nveip = 0, ncopy = 0;
	char t[320];
	struct omcid_profile was;
	bool had = omcid_profile_get() != NULL;
	if (had)
		was = *omcid_profile_get();
	for (u32 i = 0; lib && i < lib->ndev; i++) {
		const struct omcid_persona *d = omcid_persona_find(lib->p[i].name);
		struct rkv own[] = { { "gpon.onu.persona", lib->p[i].name }, END };
		strbuf sb;
		char why[200] = "";
		const char *err;
		if (!d || !d->mib || (!d->nsink && !d->router_cls))
			continue;
		ndev++;
		nprov += d->evidence == OMCID_PEV_PROVISIONAL;
		/* on its own text: both apply, under its own evidence */
		rv(&c, own, NULL);
		omcid_profile_set(&c.prof);
		snprintf(t, sizeof t, "persona resolve shape slots: %s on its own text — its sinks and router point apply", d->name);
		expect(c.prof.base && str_eq(c.prof.base->name, d->name) && c.prof.shape_device && sb_on(d), t);
		/* the copy: exported on its text, installed (a local profile, provisional) */
		sb_init(&sb, exp, sizeof exp);
		if (omcid_profile_export(&c, &sb, why, sizeof why) != 0 || !to_local(exp)) {
			snprintf(t, sizeof t, "persona resolve shape slots: %s exports on its own text (%s)", d->name, why);
			expect(false, t);
			continue;
		}
		/* (the instrument's positive control: the export on its text carries both and THE loader takes it) */
		snprintf(t, sizeof t, "persona resolve shape slots: %s's export on its own text carries its shape-bound facts and "
			 "THE loader takes it", d->name);
		expect((!d->nsink || strstr(exp, "\"sink_classes\"")) && (!d->router_cls || strstr(exp, "\"router_point\"")) &&
		       sb_loads(lib, exp, &err), t);
		for (u32 s = 0; s < ARRAY_LEN(SH); s++) {
			bool tmpl = strstr(SH[s], ".ini") != NULL;
			struct rkv off[] = { { "gpon.onu.persona", lib->p[i].name }, { tmpl ? "gpon.onu.mib_file" : "gpon.onu.uni_type", SH[s] },
					     END };
			bool ok;
			rv(&c, off, NULL);
			if (c.prof.shape_device)
				continue;   /* (its own text's port type: the text kept, C3) */
			omcid_profile_set(&c.prof);
			ok = c.prof.base && str_eq(c.prof.base->name, d->name) && sb_off(&c.prof, d);
			snprintf(t, sizeof t, "persona resolve shape slots: %s off its text (%s) — neither its sinks nor its router point "
				 "apply (%s evidence)", d->name, SH[s], d->evidence == OMCID_PEV_PROVISIONAL ? "provisional" : "confirmed");
			expect(ok, t);
			sb_init(&sb, exp, sizeof exp);
			why[0] = 0;
			err = "-";
			ok = omcid_profile_export(&c, &sb, why, sizeof why) == 0 && !strstr(exp, "\"sink_classes\"") &&
			     !strstr(exp, "\"router_point\"") && sb_loads(lib, exp, &err);
			snprintf(t, sizeof t, "persona resolve shape slots: %s off its text (%s) exports neither, and THE loader takes the "
				 "export (%s)", d->name, SH[s], why[0] ? why : err);
			expect(ok, t);
			if (str_eq(SH[s], "veip") && d->nsink) {
				u32 n = sb_veip_driven(&c);
				nveip++;
				snprintf(t, sizeof t, "persona resolve shape slots: %s under the owner's VEIP — the OLT's ext-VLAN on the "
					 "module's VEIP is driven (%u default rows laid)", d->name, (unsigned)n);
				expect(n == 3u, t);
			}
		}
		/* the installed copy, under its importer's shapes: as the original */
		if (omcid_test_lib_load(NULL, XDIR, x_read, x_list) && omcid_persona_find(g_xname)) {
			const struct omcid_persona *x = omcid_persona_find(g_xname);
			struct rkv cown[] = { { "gpon.onu.persona", g_xname }, END };
			struct rkv cveip[] = { { "gpon.onu.persona", g_xname }, { "gpon.onu.uni_type", "veip" }, END };
			struct rkv ctmpl[] = { { "gpon.onu.persona", g_xname }, { "gpon.onu.mib_file", SH[2] }, END };
			ncopy++;
			rv(&c, cown, NULL);
			omcid_profile_set(&c.prof);
			snprintf(t, sizeof t, "persona resolve shape slots: %s's installed copy on its text — its sinks and router point "
				 "apply", d->name);
			expect(c.prof.base == x && x->local && c.prof.shape_device && sb_on(x), t);
			rv(&c, ctmpl, NULL);
			omcid_profile_set(&c.prof);
			snprintf(t, sizeof t, "persona resolve shape slots: %s's installed copy under its importer's template — neither "
				 "applies", d->name);
			expect(c.prof.base == x && !c.prof.shape_device && sb_off(&c.prof, x), t);
			rv(&c, cveip, NULL);
			if (!c.prof.shape_device) {
				omcid_profile_set(&c.prof);
				snprintf(t, sizeof t, "persona resolve shape slots: %s's installed copy under its importer's VEIP — neither "
					 "applies", d->name);
				expect(c.prof.base == x && sb_off(&c.prof, x), t);
			}
		} else {
			snprintf(t, sizeof t, "persona resolve shape slots: %s's copy installs (%s)", d->name, g_xname);
			expect(false, t);
		}
		omcid_profile_set(had ? &was : NULL);   /* (before the sweep frees the copy) */
		omcid_test_lib_sweep();
	}
	snprintf(t, sizeof t, "persona resolve shape slots: the shipped devices stating a sink or a router point were all read (%u, "
		 "%u provisional, %u under the VEIP with a sink, %u copies)", (unsigned)ndev, (unsigned)nprov, (unsigned)nveip,
		 (unsigned)ncopy);
	SAY("  %s\n", t);
	expect(ndev >= 4u && nprov >= 2u && nveip >= 2u && ncopy == ndev, t);
}
OMCID_UTEST(t_persona_resolve_shape_slots);

/* ================================================================================================ the library document */
static void t_persona_resolve_library(void)
{
	static const char *const KN[3] = { "rows", "text", "no" };
	static char buf[131072];
	const struct omcid_library *lib = omcid_test_library();
	struct omcid_rbjson j;
	struct jv doc, v;
	strbuf sb;
	char t[64];
	u32 ndev, nlab = 0, nlab_named = 0;
	sb_init(&sb, buf, sizeof buf);
	sb_putc(&sb, '{');
	omcid_profile_library_render(omcid_rbjson_init(&j, &sb, false), lib);
	sb_putc(&sb, '}');
	expect(sb_ok(&sb) && jv_strict(buf, (u32)sb.len, 16, true, &doc) && jv_get(doc, "devices", &v) &&
	       (ndev = jv_count(v)) == lib->ndev && jv_get(doc, "families", &v) && jv_count(v) == lib->n - lib->ndev &&
	       jv_get_s64(doc, "v", -1) == 1 && !jv_get(doc, "schema", &v) && !jv_get(doc, "tool", &v) && !jv_get(doc, "stacks", &v),
	       "persona resolve library: the library document is a bare object — every device and every family of the library");
	/*@ (W1334 part T21: the label devices — labels.json's, omcid_test_label_device (part T29) — each named in the document, at
	 * least one; no floor: a label leaves when its box lands as a model) */
	for (u32 i = 0; i < lib->ndev; i++) {
		char nm[96];
		if (!omcid_test_label_device(&lib->p[i]))
			continue;
		snprintf(nm, sizeof nm, "{\"name\":\"%s\"", lib->p[i].name);
		nlab++;
		nlab_named += strstr(buf, nm) != NULL;
	}
	expect(nlab >= 1 && nlab_named == nlab && strstr(buf, "{\"name\":\"fgw6\",\"label\":\"MEO FGW6 (Altice Labs GR141IG)\"") &&
	       strstr(buf, "\"family\":\"broadcom\",\"grade\":\"model\",") &&
	       strstr(buf, "\"auto\":true,\"installed\":false,\"service_point\":{\"class\":11,\"words\":null},\"cells\":[{\"id\":\"vendor_id\","
			   "\"value\":\"PTIN\",\"state\":\"value\"},{\"id\":\"equipment_id\",\"value\":\"GR141IG\",\"state\":\"value\"},"
			   "{\"id\":\"ont_version\",\"value\":\"3NTRGW1330r020\",\"state\":\"value\"}") &&
	       /*@ (W1443 GD: the last two TEXT models with router advice, gr241 and the D-Link, carry rows beside their texts) */
	       strstr(buf, "\"router_advice\":true,\"instances\":{\"known\":\"rows\"},\"g\":") &&
	       /*@ (W1446 FL: the picker's fidelity mark after the instances' kind — each device's checked below — and the asks table) */
	       strstr(buf, "\"fidelity_asks\":{") &&
	       strstr(buf, "{\"name\":\"gr241\"") && strstr(buf, "{\"name\":\"lantiq\"") &&
	       strstr(buf, "{\"name\":\"huawei\",\"label\":") && !strstr(buf, "\"prefixes\""),
	       "persona resolve library: a device's picker fields (label, family, grade, auto, installed, service point, the cells its "
	       "model states, whether it has router advice, its instances' kind, its fidelity mark), the label devices among them; a family's texts");
	/*@ W1446 FL: EVERY device's picker mark is its own fidelity entry — the grade and the line word of what lib_dist compiled from
	 * tools/corpus/fidelity.json — and null where the library holds none (an installed model's is its based_on device's:
	 * t_persona_fidelity) */
	{
		u32 fl_ok = 0;
		for (u32 i = 0; i < lib->ndev; i++) {
			const struct omcid_persona *p = &lib->p[i];
			struct jv e, g, l;
			char path[32], w[16] = "", nm[64] = "";
			snprintf(path, sizeof path, "devices.%u", (unsigned)i);
			if (!jv_get(doc, path, &e) || !jv_get_str(e, "name", nm, sizeof nm) || !str_eq(nm, p->name) ||
			    !jv_get(e, "g", &g) || !jv_get(e, "l", &l))
				continue;
			if (p->local || (p->fid ? jv_get_s64(e, "g", -1) == (s64)p->fid->g && jv_str(l, w, sizeof w) &&
						  str_eq(w, omcid_fid_word(0, p->fid->l)) && jv_get_s64(e, "k", -1) == (s64)p->fid->k &&
						  jv_get_s64(e, "z", -1) == (s64)p->fid->z :
						  jv_is_null(g) && jv_is_null(l) && jv_get(e, "z", &g) && jv_is_null(g)))
				fl_ok++;
			else
				SAY("  persona resolve library: %s's picker mark is not its fidelity entry's\n", p->name);
		}
		expect(fl_ok == lib->ndev, "persona resolve library: every device's g / l is its own fidelity entry's grade and line, "
		       "null where it has none");
	}
	/*@ EVERY entry of the shipped library against the library itself (W1334 §5.6 "The picker's list"): its cells[] are the cells
	 * its model states — one row each, in the tables' order (a cell no value row names would be left out: none may be) —, its
	 * family the model's, its service point the model's port type (omcid_prof_model_uni; null where it states no shape), its
	 * instances' kind the model's —
	 * `rows` (its rows document named), `text` (its own MIB text), else `no` (the module's MIB): each kind at least once */
	{
		u32 bad = 0, ncells = 0, nsp = 0, nk[3] = { 0, 0, 0 };
		for (u32 i = 0; i < lib->ndev; i++) {
			const struct omcid_persona *d = &lib->p[i];
			struct jv e, c;
			char fam[40] = "", want[160];
			u8 from;
			const char *u = omcid_prof_model_uni(d, &from);
			s64 cls = -1;
			u32 k3 = 0;
			bool okd = lib_entry(doc, d->name, &e) && jv_get(e, "cells", &c) && jv_count(c) == d->ncells;
			if (okd) {
				(void)jv_get_str(e, "family", fam, sizeof fam);
				okd = d->family_name ? str_eq(fam, d->family_name) : jv_get(e, "family", &v) && jv_is_null(v);
				/* (a model that states no shape: null — nothing to say; else the class, or null with the words why) */
				if (from != OMCID_BY_MODEL) {
					cls = 0;
					okd = okd && jv_get(e, "service_point", &v) && jv_is_null(v);
				} else {
					cls = jv_get(e, "service_point.class", &v) && jv_is_null(v) ? 0 :
					      jv_get_s64(e, "service_point.class", -1);
					okd = okd && cls == (u && str_eq(u, "pptp") ? 11 : u && str_eq(u, "veip") ? 329 : 0) &&
					      (cls || (jv_get_str(e, "service_point.words", want, sizeof want) && want[0]));
				}
				k3 = d->rows_named ? 0u : d->mib ? 1u : 2u;
				okd = okd && jv_get_str(e, "instances.known", want, sizeof want) && str_eq(want, KN[k3]);
				nk[k3] += okd;
			}
			for (u32 k = 0; okd && k < d->ncells; k++) {
				snprintf(want, sizeof want, "%u.id", (unsigned)k);
				okd = jv_get_str(c, want, fam, sizeof fam) && omcid_prof_row(fam) >= 0;
			}
			ncells += okd ? d->ncells : 0;
			nsp += okd && cls;
			if (!okd && bad++ < 3)
				SAY("  persona resolve library: the entry of %s is not its model's (cells %u, family %s, service point %d)\n",
				    d->name, (unsigned)d->ncells, d->family_name ? d->family_name : "-", (int)cls);
		}
		expect(!bad && ncells && nsp && nk[0] && nk[1] && nk[2], "persona resolve library: every shipped entry's cells[] are the "
		       "cells its model states (one row each), its family the model's, its service point the model's port type and its "
		       "instances' kind the model's (rows, text and no each present)");
		SAY("  persona resolve library: %u entries, %u cells, %u with a service point, instances rows %u / text %u / no %u; "
		    "%u bytes\n", (unsigned)lib->ndev, (unsigned)ncells, (unsigned)nsp, (unsigned)nk[0], (unsigned)nk[1], (unsigned)nk[2],
		    (unsigned)sb.len);
	}
	/*@ (W1334 §5.6, part O3: r683's word lists `quirks` and `facts` left with their words — the policy's words and the fact
	 * kinds are the tables `config_onu keys` prints) */
	expect(!jv_get(doc, "quirks", &v) && !jv_get(doc, "facts", &v) &&
	       jv_get(doc, "actions", &v) && jv_count(v) == 8 && jv_get_str(doc, "actions.5", t, sizeof t) &&
	       str_eq(t, "get_current_data"), "persona resolve library: the row grammar's words (actions: ONE "
	       "vocabulary)");
	if (!sb_ok(&sb) || !strstr(buf, "\"router_advice\":true,\"instances\""))
		SAY("  %u bytes: %.900s\n", (unsigned)sb.len, buf);
	/* (the writer's buffer, OMCID_LIB_DOC_MAX, is proven at the loader's caps by omcid_test_profile.c t_persona_docs_size_library) */
	/* the library with a model document installed: what it HOLDS (its notes, its cells — the values of the unit it was exported
	 * from) is its owner's and never in the document — LIBCANARY is planted in each; what the module derives of it is */
	{
#define LIBCANARY "LIBCANARY1189"   /* status_check.py also looks for its hex */
		const struct omcid_library *l;
		struct jv e;
		bool ok;
		strlcpy(g_xname, "x_fixture", sizeof g_xname);
		snprintf(g_xjson, sizeof g_xjson, "{\"format\": 4, \"device\": {\"name\": \"x_fixture\", \"label\": \"a profile of "
			 "the owner's\", \"oem\": \"" LIBCANARY " notes\", \"family\": \"huawei\", \"uni_type\": \"veip\", \"cells\": "
			 "{\"257.1\": {\"text\": \"" LIBCANARY "\"}}}}");
		l = omcid_test_lib_load(NULL, XDIR, x_read, x_list);   /* (THE loader; the tests' library current again) */
		omcid_test_lib_base();
		ok = l && l->loaded && l->nlocal == 1 && l->local[0].loaded;
		sb_init(&sb, buf, sizeof buf);
		sb_putc(&sb, '{');
		omcid_profile_library_render(omcid_rbjson_init(&j, &sb, false), l);
		sb_puts(&sb, "}\n");
		expect(ok && sb_ok(&sb) && strstr(buf, "{\"name\":\"x_fixture\",\"label\":\"a profile of the owner's\",\"oem\":null,"
						   "\"family\":\"huawei\",\"grade\":\"provisional\",") &&
		       !strstr(buf, LIBCANARY) && jv_strict(buf, (u32)sb.len - 1u, 16, true, &doc) && jv_get(doc, "devices", &v) &&
		       jv_count(v) == lib->ndev + 1 && lib_entry(doc, "x_fixture", &e) && installed_bare(e) &&
		       jv_get_s64(e, "service_point.class", -1) == 329,
		       "persona resolve library: with a model document installed the document lists it — its name, label, family, "
		       "grade and service point; nothing the document holds is in it");
		if (!ok)
			SAY("  the local profile does not load: %s\n", l && l->nlocal ? l->local[0].error : l ? l->error : "no memory");
#if !defined(__mips__)
		{
			const char *dir = getenv("OMCID_STATUS_JSON");
			if (dir && *dir && ok && sb_ok(&sb)) {
				char path[512];
				FILE *f;
				snprintf(path, sizeof path, "%s/library", dir);
				(void)mkdir(path, 0755);
				snprintf(path, sizeof path, "%s/library/library.json", dir);
				f = fopen(path, "wb");
				expect(f && fwrite(buf, 1, sb.len, f) == sb.len, "persona resolve library: written for status_check.py");
				if (f)
					fclose(f);
				snprintf(path, sizeof path, "%s/library/library.canaries", dir);
				f = fopen(path, "wb");
				if (f) {
					fputs(LIBCANARY "\n", f);
					fclose(f);
				}
			}
		}
#endif
		omcid_test_lib_sweep();
#undef LIBCANARY
	}
}
OMCID_UTEST(t_persona_resolve_library);

/*@ ---- W1446 FL (TASKS #871): A MODEL'S FIDELITY through THE loader ----
 * The compiled synthetic library (src/presets/test/compiled: lib_dist.py compiled test/lib_rows/fidelity.json, a hand-made
 * sample of I1, into it): a device the file names carries its entry, every member as written; one it names not carries none;
 * the asks table holds the asks the devices name (the unused one left out by the compiler). Then an INSTALLED profile document
 * made from synth_rows (its export through to_local): with the `based_on` the installer writes (src/profile/pf_doc.c
 * pf_import_read) the picker's list shows the model's grade and line on it; without one, null — a silent loss would leave every
 * owner's copy of a model with no fidelity shown */
#define FL_LIB  "src/presets/test/compiled/personas.json"
#define FL_TMPL "src/presets/test/lib_rows/persona/"
#define FL_WITH ",\"g\":2,\"l\":\"none\",\"s\":\"firmware\",\"k\":41,\"i\":3,\"u\":2,\"p\":null,\"z\":6}"   /* (p: not stated) */
#define FL_BARE ",\"g\":null,\"l\":null,\"s\":null,\"k\":null,\"i\":null,\"u\":null,\"p\":null,\"z\":null}"
static void t_persona_fidelity(void)
{
	static struct omcid_cfg c;
	static char xb[262144], doc[1u << 17], plain[OMCID_LIB_LOCAL_TEXT_MAX];
	static const struct rkv by_name[] = { { "gpon.onu.persona", "synth_rows" }, END };
	const struct omcid_library *l;
	const struct omcid_persona *rows = NULL, *vnd = NULL, *none = NULL;
	const struct omcid_fid *f;
	struct omcid_rbjson j;
	strbuf sb;
	char why[200] = "", want[96];
	bool ok, asks_ok, with_ok = false, bare_ok = false;
	omcid_test_lib_sweep();
	l = omcid_library_refresh(FL_LIB, FL_TMPL, NULL, omcid_test_lib_read, NULL, NULL);
	for (u32 i = 0; l && l->loaded && i < l->ndev; i++) {
		const struct omcid_persona *p = &l->p[i];
		if (str_eq(p->name, "synth_rows"))
			rows = p;
		else if (str_eq(p->name, "synth_vnd"))
			vnd = p;
		else if (!p->fid && !none)
			none = p;
	}
	f = rows ? rows->fid : NULL;
	ok = f && vnd && vnd->fid && none && f->g == 2 && f->l == OMCID_FID_L_NONE && str_eq(omcid_fid_word(1, f->s), "firmware") &&
	     f->k == 41 && f->i == 3 && f->u == 2 && f->z == 6 && f->nua == 2 && str_eq(f->ua[0], "263.5") &&
	     str_eq(f->ua[1], "11.8") && f->nasks == 1 && str_eq(f->asks[0], "synth_get_263") &&
	     !f->has_p && vnd->fid->g == 1 && vnd->fid->l == OMCID_FID_L_RUNS && str_eq(omcid_fid_word(1, vnd->fid->s), "text") &&
	     vnd->fid->nasks == 2 && vnd->fid->nua == 4 && str_eq(vnd->fid->ua[3], "262.in_use");   /* (a value no one attribute holds) */
	asks_ok = l && l->nfasks == 2;
	for (u32 i = 0; asks_ok && i < l->nfasks; i++)
		asks_ok = !str_eq(l->fasks[i].id, "synth_unused") && str_eq(l->fasks[i].where, "original") &&
			  l->fasks[i].priv == str_eq(l->fasks[i].id, "synth_get_263") &&
			  str_eq(l->fasks[i].family, "synthetic") && l->fasks[i].ncmds >= 1u && l->fasks[i].doc;
	if (!ok || !asks_ok)
		SAY("  persona fidelity: the compiled library: %s\n", !l ? "(none)" : !l->loaded ? l->error : "an entry differs");
	expect(ok && asks_ok, "persona fidelity: the compiled library's devices carry the entries lib_dist wrote (grade, line, "
	       "source, the four counts, the unknown attributes, the ask ids), a device the file names not none, and the asks "
	       "table the devices name — the unused ask left out");
	/* the installed copy, with based_on and without */
	if (ok) {
		rv(&c, by_name, NULL);
		sb_init(&sb, xb, sizeof xb);
		ok = omcid_profile_export(&c, &sb, why, sizeof why) == 0 && to_local(xb) && strlen(g_xjson) < sizeof plain;
		if (!ok)
			SAY("  persona fidelity: synth_rows does not export: %s\n", why);
	}
	if (ok) {
		memcpy(plain, g_xjson, strlen(g_xjson) + 1);
		for (int pass = 0; pass < 2; pass++) {
			size_t n = strlen(plain);
			const char *e;
			memcpy(g_xjson, plain, n + 1);
			if (pass == 0)   /* (the installer's member, after the model: {"format": 4, "device", "model", "based_on"}) */
				snprintf(g_xjson + n - 1, sizeof g_xjson - (n - 1), ", \"based_on\": {\"name\": \"synth_rows\"}}");
			omcid_test_lib_sweep();
			l = omcid_library_refresh(FL_LIB, FL_TMPL, XDIR, x_read, x_list, NULL);
			if (!l || !l->loaded || l->nlocal != 1 || !l->local[0].loaded) {
				SAY("  persona fidelity: the installed copy (%s) does not load: %s\n", pass ? "no based_on" : "based_on",
				    !l ? "(none)" : l->nlocal ? l->local[0].error : l->error);
				continue;
			}
			sb_init(&sb, doc, sizeof doc);
			sb_putc(&sb, '{');
			omcid_profile_library_render(omcid_rbjson_init(&j, &sb, false), l);
			sb_putc(&sb, '}');
			snprintf(want, sizeof want, "{\"name\":\"%s\"", g_xname);
			e = sb_ok(&sb) ? strstr(doc, want) : NULL;
			e = e ? strstr(e, "\"instances\":") : NULL;
			if (pass == 0)
				with_ok = e && !strncmp(strchr(e, '}') + 1, FL_WITH, sizeof FL_WITH - 1u);
			else
				bare_ok = e && !strncmp(strchr(e, '}') + 1, FL_BARE, sizeof FL_BARE - 1u);
			if (pass == 0 ? !with_ok : !bare_ok)
				SAY("  persona fidelity: the installed copy %s (%s): %.60s\n", g_xname, pass ? "no based_on" : "based_on",
				    e ? e : "(not in the picker's list)");
		}
	}
	expect(with_ok && bare_ok, "persona fidelity: an installed copy of synth_rows shows the model's grade and line in the picker's "
	       "list when its document names the device it was made from (based_on), and null when it names none");
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_persona_fidelity);

/*@ ================================================================================ W1334 part O6d: THE TABLE, cell by cell
 * (W1431 §2; the part's section W1334_parts/O6d.md THE TABLE). A synthetic model `atab` (evidence model, chosen by name) states
 * one class entry per STATE of an attribute — a RESTATEMENT (attrs with access words: each of the access table's seven words, an
 * item without a word, absent, not read, not_uploaded, a table attribute), a BARE entry (no access words: access writable /
 * read-only, nothing stated of the attribute, absent, present, not_uploaded, a table attribute, an attribute omcid's class does not
 * let the OLT read) — over classes of omcid's model picked here (their sizes and words are omcid's own), and NONE (a class no
 * layer states: each word omcid's model holds, a table attribute). For each state × each row word (r rw absent present): the
 * owner's ONE row over the state's attribute -> THE VERDICT (applied / same / refused and why), THE FACT (the attribute as the
 * class fact holds it after the row: in the set / absent / neither, the word or the writability, not_uploaded) and, applied, THE
 * FIXPOINT — the export installed as a local profile with nothing else: the same profile and model keys, the same class fact
 * (every attribute-state member of the class, its layout), the same answers. Then ME 336 restated on its SECOND layout (by name,
 * and with a row): `layout: 2` exported, a fixpoint. Then `=absent` moves no answer: the OLT's Get and Set of a restated
 * attribute the owner's row makes absent are answered as where the model itself leaves the attribute out.
 * W1334 part O6h (the second reader's three findings, the coordinator's rulings): `r` / `rw` lay the attribute PRESENT on every
 * form (a bare entry, none); and THE FORM after rows — a restatement whose worded attributes all go absent is exported as a
 * restatement, its copy one, and a later row lays on the copy as on the original (t_persona_attr_form).
 * W1334 part O6i (W1434 §5.2): `absent` HIDES, IT NEVER UNMAKES — the attribute is laid HELD ("H": absent for the OLT, its word
 * or writability, its default and its place in a Create's content kept) on every form, a default of any value among them (the
 * states `defaults` and `defaults zero`); over one already absent `same`; and the state `held` (a model's `unsupported`):
 * `absent` same, `r` / `rw` / `present` shown again. The fixpoint's class fact compares `unsupported` too */
#define AT_PATH "src/presets/test/compiled/<the attribute table library>"
static char g_doc_at[1u << 17];   /* the library's text */
enum { AT_RESTATED, AT_BARE, AT_NONE };
static const char *const AT_FORM[] = { "restated", "bare", "none" };
struct at_state {
	u8 form;
	const char *state;          /* the TABLE's column */
	const char *was;            /* the attribute before the row (at_desc) */
	const char *want[4];        /* r rw absent present: "S" same, "R" refused (unreadable), else the attribute after (at_desc) */
	/* filled by at_build: the class and the attribute (0: no class of omcid's has the state — the cell NOT HELD) */
	u16 cls;
	u8 n;
};
/* omcid's model holds R RW RWS RS W (s/model_words.py on omcid_model.c, DATA): the NONE form's words are read below from the
 * model itself — a word it does not hold is no state of the target */
static struct at_state g_at[] = {
	{ AT_RESTATED, "R", "P/R", { "S", "P/RW", "H/R", "S" }, 0, 0 },
	{ AT_RESTATED, "RW", "P/RW", { "P/R", "S", "H/RW", "S" }, 0, 0 },
	{ AT_RESTATED, "RWS", "P/RWS", { "P/RS", "S", "H/RWS", "S" }, 0, 0 },
	{ AT_RESTATED, "RS", "P/RS", { "S", "P/RWS", "H/RS", "S" }, 0, 0 },
	{ AT_RESTATED, "W", "P/W", { "P/R", "P/RW", "H/W", "S" }, 0, 0 },
	{ AT_RESTATED, "-", "P/-", { "P/R", "P/RW", "H/-", "S" }, 0, 0 },
	{ AT_RESTATED, "WS", "P/WS", { "P/RS", "P/RWS", "H/WS", "S" }, 0, 0 },
	{ AT_RESTATED, "no word", "P/nw", { "P/RS", "P/RWS", "H/nw", "S" }, 0, 0 },      /* (omcid's word RWS: its S kept) */
	{ AT_RESTATED, "absent", "AB/nw", { "P/RS", "P/RWS", "S", "P/nw" }, 0, 0 },
	{ AT_RESTATED, "not read", "N/nw", { "P/RS", "P/RWS", "H/nw", "P/nw" }, 0, 0 },
	{ AT_RESTATED, "not_uploaded", "P/RW/nu", { "P/R/nu", "S", "H/RW", "S" }, 0, 0 },
	{ AT_RESTATED, "table", "P/RW", { "P/R", "S", "H/RW", "S" }, 0, 0 },
	/* (an attribute with a default: absent hides it and KEEPS it — part O6i; O6d's amendment 1 took it away, O6h refused a
	 * non-zero one) */
	{ AT_RESTATED, "defaults", "P/RW/d", { "P/R/d", "S", "H/RW/d", "S" }, 0, 0 },
	{ AT_RESTATED, "defaults zero", "P/RW/d", { "P/R/d", "S", "H/RW/d", "S" }, 0, 0 },
	/* (part O6i: a model's `unsupported` attribute — absent: so already; r / rw / present show it again) */
	{ AT_RESTATED, "held", "H/RWS", { "P/RS", "P/RWS", "S", "P/RWS" }, 0, 0 },
	/* (part O6h: `r` / `rw` state the attribute whole — the OLT reads it: PRESENT, and its writability) */
	{ AT_BARE, "access writable", "N/w1", { "P/w0", "P/w1", "H/w1", "P/w1" }, 0, 0 },
	{ AT_BARE, "access read-only", "N/w0", { "P/w0", "P/w1", "H/w0", "P/w0" }, 0, 0 },
	{ AT_BARE, "no word", "N/w-", { "P/w0", "P/w1", "H/w-", "P/w-" }, 0, 0 },
	{ AT_BARE, "absent", "AB/w-", { "P/w0", "P/w1", "S", "P/w-" }, 0, 0 },
	{ AT_BARE, "present", "P/w-", { "P/w0", "P/w1", "H/w-", "S" }, 0, 0 },
	{ AT_BARE, "not_uploaded", "N/w-/nu", { "P/w0/nu", "P/w1/nu", "H/w-", "P/w-/nu" }, 0, 0 },
	{ AT_BARE, "table", "N/w-", { "P/w0", "P/w1", "H/w-", "P/w-" }, 0, 0 },
	{ AT_BARE, "not readable", "N/w-", { "R", "R", "H/w-", "P/w-" }, 0, 0 },
	{ AT_BARE, "defaults", "N/w-/d", { "P/w0/d", "P/w1/d", "H/w-/d", "P/w-/d" }, 0, 0 },
	{ AT_BARE, "defaults zero", "N/w-/d", { "P/w0/d", "P/w1/d", "H/w-/d", "P/w-/d" }, 0, 0 },
	{ AT_BARE, "held", "H/w-", { "P/w0", "P/w1", "S", "P/w-" }, 0, 0 },
	{ AT_NONE, "R", "N/w-", { "P/w0", "P/w1", "H/w-", "P/w-" }, 0, 0 },
	{ AT_NONE, "RW", "N/w-", { "P/w0", "P/w1", "H/w-", "P/w-" }, 0, 0 },
	{ AT_NONE, "RWS", "N/w-", { "P/w0", "P/w1", "H/w-", "P/w-" }, 0, 0 },
	{ AT_NONE, "RS", "N/w-", { "P/w0", "P/w1", "H/w-", "P/w-" }, 0, 0 },
	{ AT_NONE, "W", "N/w-", { "R", "R", "H/w-", "P/w-" }, 0, 0 },
	{ AT_NONE, "table", "N/w-", { "P/w0", "P/w1", "H/w-", "P/w-" }, 0, 0 },
};
static const char *const AT_WORD[] = { "r", "rw", "absent", "present" };

/* omcid's word of attribute a (the access table's), "" for a combination no word says */
static const char *at_word_of(const struct omcid_model_attr *ma)
{
	const char *w = omcid_library_access_word(omcid_library_access_index((ma->prop & OMCID_AP_RD) != 0,
									    (ma->prop & OMCID_AP_WR) != 0, (ma->prop & OMCID_AP_SBC) != 0));
	return w ? w : "";
}
static bool at_table(const struct me_class *k, const struct omcid_model_attr *ma)
{
	return (ma->prop & OMCID_AP_TABLE) || (k->tbl && (k->tbl->tbl_mask & omci_attr_bit(ma->n)));
}
static u16 g_at_ref[4];   /* the refused forms' classes: a class stated per OLT (`when`), known false, a derived class; and (part
			   * O6h) the FORM case's: a restatement of two items, neither with a word (part O6i; t_persona_attr_form) */
static u8 g_at_form[2];   /* ... its two attributes: the one an owner's row hides, the one a later row lays */
static bool at_taken(u16 cls)
{
	if (cls == 278u || cls == 336u)   /* (the request test's class; the second layout's own case) */
		return true;
	for (u32 i = 0; i < ARRAY_LEN(g_at_ref); i++)
		if (g_at_ref[i] == cls)
			return true;
	for (u32 i = 0; i < ARRAY_LEN(g_at); i++)
		if (g_at[i].cls == cls)
			return true;
	return false;
}
/* a class of omcid's model a state's entry can be written over: one layout, no capability, no PM, its registered class's every
 * attribute in its model; and not one of the identity's classes (their cells are their own rows) */
static bool at_usable(const struct omcid_model_class *mc, const struct me_class **k)
{
	u16 id = mc->class_id;
	if (!mc->fallback || omcid_class_nlayouts(id) != 1u || omcid_class_is_capability(id) || (mc->flags & OMCID_MP_PM) ||
	    id == 7u || id == 131u || id == 256u || id == 257u || at_taken(id) || !(*k = omcid_class_layout(id, 1u)) ||
	    (*k)->nattr < 2u)
		return false;
	for (u8 i = 0; i < (*k)->nattr; i++)
		if (!omcid_model_attr(mc, (*k)->attrs[i].number))
			return false;
	return true;
}
/* the state's attribute: its model word (want, "" any), a table attribute or not; NULL when the model holds none */
static void at_pick(struct at_state *s, const char *want, bool table)
{
	for (u32 i = 0; i < omcid_model_nclasses; i++) {
		const struct omcid_model_class *mc = &omcid_model_classes[i];
		const struct me_class *k;
		if (!at_usable(mc, &k))
			continue;
		for (u8 a = 0; a < k->nattr; a++) {
			const struct omcid_model_attr *ma = omcid_model_attr(mc, k->attrs[a].number);
			bool other = false;
			for (u8 b = 0; b < k->nattr; b++) {   /* (another readable attribute that is no table: a bare entry's statement) */
				const struct omcid_model_attr *mb = omcid_model_attr(mc, k->attrs[b].number);
				other = other || (b != a && (mb->prop & OMCID_AP_RD) && !at_table(k, mb));
			}
			if (other && at_table(k, ma) == table && (!want[0] || str_eq(at_word_of(ma), want))) {
				s->cls = mc->class_id;
				s->n = k->attrs[a].number;
				return;
			}
		}
	}
}
static const struct me_attr *attr_of_n(const struct me_class *k, u8 n)
{
	for (u8 i = 0; k && i < k->nattr; i++)
		if (k->attrs[i].number == n)
			return &k->attrs[i];
	return NULL;
}
/* the readable attribute of k the bare entry states (the first that is no table and is not n) */
static u8 at_other(const struct me_class *k, u8 n)
{
	const struct omcid_model_class *mc = omcid_model_layout(k->class_id, 1u);
	for (u8 b = 0; b < k->nattr; b++) {
		const struct omcid_model_attr *mb = omcid_model_attr(mc, k->attrs[b].number);
		if (k->attrs[b].number != n && (mb->prop & OMCID_AP_RD) && !at_table(k, mb))
			return k->attrs[b].number;
	}
	return 0;
}
/* `"defaults": [{n, hex}…]` — attribute t's default and the other readable attribute's (at_other), each a non-zero one (its first
 * byte 01) at its size on layout L — t's all zero where `zero` (part O6h: the state `defaults zero`): a row that takes t's away
 * (the zero one: a non-zero one is refused) leaves the other's, and the entry keeps an image */
static bool at_defaults(const char *st) { return str_eq(st, "defaults") || str_eq(st, "defaults zero"); }
static void at_default(strbuf *sb, u16 id, u8 lay, u8 t, bool zero)
{
	const struct me_class *k = omcid_class_layout(id, lay);
	u8 o = k ? at_other(k, t) : 0;
	bool first = true;
	sb_puts(sb, ", \"defaults\": [");
	for (u8 i = 0; k && i < k->nattr; i++)
		if (k->attrs[i].number == t || k->attrs[i].number == o) {
			sb_printf(sb, "%s{\"n\": %u, \"hex\": \"%s", first ? "" : ", ", (unsigned)k->attrs[i].number,
				  zero && k->attrs[i].number == t ? "00" : "01");
			for (u8 b = 1; b < k->attrs[i].size; b++)
				sb_puts(sb, "00");
			sb_puts(sb, "\"}");
			first = false;
		}
	sb_putc(sb, ']');
}
/* every attribute of layout L of class id restated with omcid's own word, the target t (0: none) laid as the state says */
static void at_attrs(strbuf *sb, u16 id, u8 lay, u8 t, const struct at_state *s)
{
	const struct me_class *k = omcid_class_layout(id, lay);
	const struct omcid_model_class *mc = omcid_model_layout(id, lay);
	bool first = true;
	sb_puts(sb, "\"attrs\": [");
	for (u8 i = 0; k && i < k->nattr; i++) {
		const struct me_attr *a = &k->attrs[i];
		const struct omcid_model_attr *ma = omcid_model_attr(mc, a->number);
		const char *w = at_word_of(ma);
		if (a->number == t && s && (str_eq(s->state, "absent") || str_eq(s->state, "not read")))
			continue;
		sb_printf(sb, "%s{\"n\": %u, \"size\": %u", first ? "" : ", ", (unsigned)a->number, (unsigned)a->size);
		if (a->number == t && s && !str_eq(s->state, "no word") && !str_eq(s->state, "held"))
			w = str_eq(s->state, "not_uploaded") || str_eq(s->state, "table") || at_defaults(s->state) ? "RW" : s->state;
		if (!(a->number == t && s && str_eq(s->state, "no word")) && w[0])
			sb_printf(sb, ", \"access\": \"%s\"", w);
		if (at_table(k, ma))
			sb_puts(sb, ", \"table\": true");
		sb_putc(sb, '}');
		first = false;
	}
	sb_putc(sb, ']');
	if (t && s && str_eq(s->state, "not read"))
		sb_printf(sb, ", \"not_read\": [%u]", (unsigned)t);
	if (t && s && str_eq(s->state, "not_uploaded"))
		sb_printf(sb, ", \"not_uploaded\": [%u]", (unsigned)t);
	if (t && s && at_defaults(s->state))
		at_default(sb, id, lay, t, str_eq(s->state, "defaults zero"));
	if (t && s && str_eq(s->state, "held"))   /* (part O6i: a model's held attribute — its item and word kept, then the list) */
		sb_printf(sb, ", \"unsupported\": [%u]", (unsigned)t);
}
/* the library: atab (one entry per restated and bare state, 336 on its second layout, 278 restated with attribute 3 RW) and atab2
 * (the same but 278's attribute 3 left out: the model's own absent; and — part O6i — the two `held` states, whose cells run on
 * it: a profile's export holds at most 32 class entries, and atab's NONE cells add one) */
static bool at_build(void)
{
	strbuf sb;
	/* (the picks made afresh: a second build — part O6h's form and export tests — picks the same classes as the first) */
	for (u32 i = 0; i < ARRAY_LEN(g_at); i++)
		g_at[i].cls = 0, g_at[i].n = 0;
	memset(g_at_ref, 0, sizeof g_at_ref);
	sb_init(&sb, g_doc_at, sizeof g_doc_at);
	for (u32 i = 0; i < ARRAY_LEN(g_at); i++) {
		struct at_state *s = &g_at[i];
		const char *st = s->state;
		if (s->form == AT_RESTATED)
			at_pick(s, str_eq(st, "no word") || str_eq(st, "absent") || str_eq(st, "not read") || str_eq(st, "held") ? "RWS" :
				   str_eq(st, "not_uploaded") || str_eq(st, "table") || at_defaults(st) ? "RW" : "",
				   str_eq(st, "table"));
		else if (s->form == AT_BARE)
			at_pick(s, str_eq(st, "not readable") ? "W" : "RW", str_eq(st, "table"));
		else
			at_pick(s, str_eq(st, "table") ? "RW" : st, str_eq(st, "table"));
	}
	for (u32 i = 0; i < ARRAY_LEN(g_at_ref); i++) {   /* (any usable class: each refused form's own) */
		struct at_state x = { AT_NONE, "", "", { "", "", "", "" }, 0, 0 };
		at_pick(&x, "", false);
		g_at_ref[i] = x.cls;
	}
	for (u32 d = 0; d < 2u; d++) {
		bool first = true;
		sb_printf(&sb, "%s{\"name\": \"%s\", \"label\": \"Attribute table %u\", \"evidence\": \"model\", \"evidence_from\": "
			  "[\"firmware\"], \"cells\": {\"256.1\": {\"text\": \"ATAB\"}, \"257.1\": {\"text\": \"AT-TAB-%u\"}}, "
			  "\"classes\": [", d ? ", " : "{\"format\": 4, \"devices\": [", d ? "atab2" : "atab", (unsigned)d, (unsigned)d);
		for (u32 i = 0; i < ARRAY_LEN(g_at); i++) {
			const struct at_state *s = &g_at[i];
			/* (part O6i: the held states on atab2 alone — atab's cells stay inside a document's 32 class entries) */
			if (!s->cls || s->form == AT_NONE || (!d && str_eq(s->state, "held")))
				continue;
			sb_printf(&sb, "%s{\"class\": %u, ", first ? "" : ", ", (unsigned)s->cls);
			first = false;
			if (s->form == AT_RESTATED) {
				at_attrs(&sb, s->cls, 1u, s->n, s);
			} else {
				u8 o = at_other(omcid_class_layout(s->cls, 1u), s->n);
				const char *st = s->state;
				if (str_eq(st, "access writable") || str_eq(st, "access read-only"))
					sb_printf(&sb, "\"access\": [{\"n\": %u, \"access\": \"%s\"}]", (unsigned)s->n, st[7] == 'w' ? "RW" : "R");
				else if (str_eq(st, "absent"))
					sb_printf(&sb, "\"absent\": [%u]", (unsigned)s->n);
				else if (str_eq(st, "present"))
					sb_printf(&sb, "\"present\": [%u]", (unsigned)s->n);
				else if (str_eq(st, "held"))   /* (part O6i: a bare entry's held attribute, its one statement) */
					sb_printf(&sb, "\"unsupported\": [%u]", (unsigned)s->n);
				else if (str_eq(st, "not_uploaded"))
					sb_printf(&sb, "\"not_uploaded\": [%u]", (unsigned)s->n);
				else if (at_defaults(st)) {
					strbuf *q = &sb;
					sb_printf(q, "\"present\": [%u]", (unsigned)o);   /* (an entry stating something else, and the default) */
					at_default(q, s->cls, 1u, s->n, str_eq(st, "defaults zero"));
				} else
					sb_printf(&sb, "\"access\": [{\"n\": %u, \"access\": \"R\"}]", (unsigned)o);
			}
			sb_putc(&sb, '}');
		}
		/* the refused forms: per OLT (a `when`), known false, a DERIVED class (omcid's + one attribute appended) */
		sb_printf(&sb, ", {\"class\": %u, \"when\": {\"olt_version\": [\"00\", \"7f\"]}, \"absent\": [%u]}",
			  (unsigned)g_at_ref[0], (unsigned)omcid_class_layout(g_at_ref[0], 1u)->attrs[0].number);
		sb_printf(&sb, ", {\"class\": %u, \"known\": false}", (unsigned)g_at_ref[1]);
		{
			const struct me_class *k = omcid_class_layout(g_at_ref[2], 1u);
			u8 last = 0;
			for (u8 i = 0; i < k->nattr; i++)
				last = k->attrs[i].number > last ? k->attrs[i].number : last;
			sb_printf(&sb, ", {\"class\": %u, ", (unsigned)g_at_ref[2]);
			at_attrs(&sb, g_at_ref[2], 1u, 0, NULL);
			sb.len -= 1u;   /* (the list's ']' reopened: one attribute appended past omcid's last) */
			sb_printf(&sb, ", {\"n\": %u, \"size\": 1, \"access\": \"R\"}]}", (unsigned)(last + 1u));
		}
		{   /* (part O6h: the FORM case — a restatement whose FORM no access word shows. Part O6i: an owner's `=absent` keeps a
		     * word it hides, so the case a row once made — a restatement with no word left — is one a model states: two items,
		     * neither worded; the form is the fact's member alone) */
			const struct me_class *k = omcid_class_layout(g_at_ref[3], 1u);
			const struct omcid_model_class *mc = omcid_model_layout(g_at_ref[3], 1u);
			const struct me_attr *wa = NULL, *na;
			for (u8 i = 0; k && i < k->nattr && !wa; i++) {
				const struct omcid_model_attr *ma = omcid_model_attr(mc, k->attrs[i].number);
				if (at_word_of(ma)[0] && !at_table(k, ma) && at_other(k, k->attrs[i].number))
					wa = &k->attrs[i];
			}
			na = wa ? attr_of_n(k, at_other(k, wa->number)) : NULL;
			g_at_form[0] = wa ? wa->number : 0;
			g_at_form[1] = na ? na->number : 0;
			if (wa && na) {
				const struct me_attr *x = wa->number < na->number ? wa : na, *y = x == wa ? na : wa;
				sb_printf(&sb, ", {\"class\": %u, \"attrs\": [", (unsigned)g_at_ref[3]);
				for (u32 j = 0; j < 2u; j++) {
					const struct me_attr *e = j ? y : x;
					sb_printf(&sb, "%s{\"n\": %u, \"size\": %u", j ? ", " : "", (unsigned)e->number, (unsigned)e->size);
					sb_putc(&sb, '}');
				}
				sb_puts(&sb, "]}");
			}
		}
		sb_puts(&sb, ", {\"class\": 336, \"layout\": 2, ");
		at_attrs(&sb, 336, 2u, 0, NULL);
		sb_puts(&sb, "}, {\"class\": 278, ");
		{
			static const struct at_state ab = { AT_RESTATED, "absent", "", { "", "", "", "" }, 0, 0 };
			at_attrs(&sb, 278, 1u, 3u, d ? &ab : NULL);
		}
		sb_puts(&sb, "}]}");
	}
	sb_puts(&sb, "]}");
	return sb_ok(&sb);
}
static long at_read(void *user, const char *path, char *buf, u32 cap)
{
	size_t n;
	if (!str_eq(path, AT_PATH))
		return x_read(user, path, buf, cap);
	n = strlen(g_doc_at);
	if (n >= cap)
		return -EFBIG;
	memcpy(buf, g_doc_at, n + 1);
	return omcid_test_fmt4(buf, cap);
}
static const struct omcid_library *at_load(bool local)
{
	return omcid_library_refresh(AT_PATH, RT_TMPL, local ? XDIR : NULL, at_read, local ? x_list : NULL, NULL);
}
/* attribute n of class fact f (NULL: none) as THE TABLE writes it: P / H / AB / N (in the set, HELD — absent for the OLT, kept
 * for the module: the class parser's `unsupported`, part O6i —, absent, neither) / the restatement's
 * word ("nw": none stated) or the bare writability (w1 writable, w0 read-only, w- none) / "/nu" when not_uploaded / "/d" when
 * it has a default */
static const char *at_desc(const struct omcid_lib_class *f, u8 n, bool restated, char *out, size_t cap)
{
	u16 b = omci_attr_bit(n);
	const char *set = !f ? "N" : (f->present & b) ? "P" : (f->unsupported & b) ? "H" : (f->absent & b) ? "AB" : "N";
	char w[8];
	if (restated && f && ((f->sbc_on | f->sbc_off) & b)) {
		const char *x = omcid_library_access_word(omcid_library_access_index(!(f->rd_off & b), (f->wr_on & b) != 0,
										   (f->sbc_on & b) != 0));
		snprintf(w, sizeof w, "%s", x ? x : "S?");
	} else if (restated) {
		snprintf(w, sizeof w, "nw");
	} else {
		snprintf(w, sizeof w, "%s", f && (f->wr_on & b) ? "w1" : f && (f->wr_off & b) ? "w0" : "w-");
	}
	snprintf(out, cap, "%s/%s%s%s", set, w, f && (f->not_uploaded & b) ? "/nu" : "", f && (f->def_mask & b) ? "/d" : "");
	return out;
}
/* every attribute-state member of a class fact and its layout, A against B: "" when equal, else the first that differs */
static const char *at_fact_diff(u16 cls, const struct omcid_lib_class *a, const struct omcid_lib_class *b)
{
	if (!a || !b)
		return a == b ? "" : "a class fact on one side only";
	if (a->present != b->present) return "present";
	if (a->absent != b->absent) return "absent";
	if (a->unsupported != b->unsupported) return "unsupported";   /* (part O6i: the held state an owner's absent lays) */
	if (a->not_uploaded != b->not_uploaded) return "not_uploaded";
	if (a->wr_on != b->wr_on || a->wr_off != b->wr_off) return "the writability masks";
	if (a->rd_on != b->rd_on || a->rd_off != b->rd_off) return "the readability masks";
	if (a->sbc_on != b->sbc_on || a->sbc_off != b->sbc_off) return "the set-by-create masks";
	if (a->def_mask != b->def_mask) return "the defaults";
	if (omcid_layout_of(cls, a->def_on) != omcid_layout_of(cls, b->def_on)) return "the layout";
	return "";
}
/* ONE CELL: base atab, the owner's one row; -> verdict + fact checked, and (applied) the fixpoint */
static u32 g_at_cases, g_at_apart, g_at_fix;
static bool at_cell(const struct at_state *s, u32 w, char *line, size_t cap)
{
	static struct omcid_cfg a, b;
	static char exp[262144], row[24];
	static struct rkv u[5], u2[2];
	struct omcid_lib_class ta, tb;
	const struct omcid_lib_class *fa, *fb;
	const struct omcid_library *l;
	const char *want = s->want[w], *d;
	char got[32], why[200] = "";
	strbuf sb;
	u8 st, wy;
	snprintf(row, sizeof row, "%u.%u=%s", (unsigned)s->cls, (unsigned)s->n, AT_WORD[w]);
	u[0] = (struct rkv){ "gpon.onu.persona", "u_t" };
	u[1] = (struct rkv){ "gpon.u_t", "profile" };
	u[2] = (struct rkv){ "gpon.u_t.base", str_eq(s->state, "held") ? "atab2" : "atab" };
	u[3] = (struct rkv){ "gpon.u_t.attr", row };
	u[4] = (struct rkv)END;
	if (!(l = at_load(false)) || !l->loaded) {
		snprintf(line, cap, "the library does not load: %s", l ? l->error : "no memory");
		return false;
	}
	rv(&a, u, NULL);
	st = a.prof.rows[OMNG_PROW_ATTR].state[0];
	wy = a.prof.rows[OMNG_PROW_ATTR].why[0];
	if (!a.prof.base || !str_eq(a.prof.base->name, u[2].v)) {
		snprintf(line, cap, "the base is %s, not %s", a.prof.base ? a.prof.base->name : "(none)", u[2].v);
		return false;
	}
	if (str_eq(want, "S") || str_eq(want, "R")) {
		bool ok = str_eq(want, "S") ? st == OMCID_CS_SAME && wy == OMCID_RW_ALREADY :
			  st == OMCID_CS_REFUSED && wy == OMCID_RW_UNREADABLE;
		g_at_apart++;
		snprintf(line, cap, "%s: %s (%s)%s", row, st == OMCID_CS_SAME ? "same" : st == OMCID_CS_REFUSED ? "refused" : "applied",
			 omcid_profile_row_why(wy) ? omcid_profile_row_why(wy) : "-", ok ? "" : " — NOT THE TABLE'S");
		return ok && a.prof.nattr == 0;
	}
	fa = omcid_prof_class_fact(&a.prof, s->cls, &ta);
	d = at_desc(fa, s->n, s->form == AT_RESTATED, got, sizeof got);
	if (st != OMCID_CS_APPLIED || !str_eq(d, want)) {
		snprintf(line, cap, "%s: %s, the attribute %s (the table: applied, %s)", row,
			 st == OMCID_CS_SAME ? "same" : st == OMCID_CS_REFUSED ? "refused" : "applied", d, want);
		return false;
	}
	g_at_cases++;
	sb_init(&sb, exp, sizeof exp);
	if (omcid_profile_export(&a, &sb, why, sizeof why) != 0 || !to_local(exp)) {
		snprintf(line, cap, "%s: applied %s, the export refused: %s", row, d, why);
		return false;
	}
	l = at_load(true);
	if (!l || !l->loaded || l->nlocal != 1 || !l->local[0].loaded) {
		snprintf(line, cap, "%s: applied %s, the installed export does not load: %s", row, d,
			 l && l->nlocal ? l->local[0].error : l ? l->error : "no memory");
		return false;
	}
	u2[0] = (struct rkv){ "gpon.onu.persona", g_xname };
	u2[1] = (struct rkv)END;
	rv(&b, u2, NULL);
	fb = omcid_prof_class_fact(&b.prof, s->cls, &tb);
	d = at_fact_diff(s->cls, fa, fb);
	if (!b.prof.base || !b.prof.base->local || !str_eq(a.prof.key, b.prof.key) || !str_eq(a.prof.model_key, b.prof.model_key) ||
	    d[0] || answers_differ(row, &a.prof, &b.prof)) {
		snprintf(line, cap, "%s: applied %s — NO FIXPOINT: base %s, key %s, model key %s, the class fact: %s", row, got,
			 b.prof.base ? b.prof.base->name : "(none)", str_eq(a.prof.key, b.prof.key) ? "equal" : "differs",
			 str_eq(a.prof.model_key, b.prof.model_key) ? "equal" : "differs", d[0] ? d : "equal");
		return false;
	}
	g_at_fix++;
	snprintf(line, cap, "%s: applied, the attribute %s — a fixpoint", row, got);
	return true;
}
static void t_persona_attr_table(void)
{
	static struct omcid_cfg a, b, c;
	static char exp[262144], line[400], t[600];
	static const struct rkv by_name[] = { { "gpon.onu.persona", "atab" }, END };
	static const struct rkv row336[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "atab" },
					     { "gpon.u_t.attr", "336.11=absent" }, END };
	static const struct rkv ab_row[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "atab" },
					     { "gpon.u_t.attr", "278.3=absent" }, END };
	static const struct rkv ab_model[] = { { "gpon.onu.persona", "atab2" }, END };
	u32 held = 0, nheld = 0;
	char why[200] = "";
	strbuf sb;
	omcid_test_lib_sweep();
	if (!at_build()) {
		expect(false, "persona attr table: the synthetic library is written");
		return;
	}
	for (u32 i = 0; i < ARRAY_LEN(g_at); i++) {
		const struct at_state *s = &g_at[i];
		if (!s->cls) {
			nheld++;
			SAY("  persona attr table: %s × %s: NOT HELD (no class of omcid's model has that state)\n", AT_FORM[s->form], s->state);
			continue;
		}
		held++;
		for (u32 w = 0; w < ARRAY_LEN(AT_WORD); w++) {
			bool ok = at_cell(s, w, line, sizeof line);
			snprintf(t, sizeof t, "persona attr table: %s × %s × %s (the attribute %s) — %s", AT_FORM[s->form], s->state,
				 AT_WORD[w], s->was, line);
			expect(ok, t);
		}
	}
	SAY("  persona attr table: %u states held of %u, %u not held; %u applied cells each a fixpoint of %u, %u cells counted apart "
	    "(same / refused)\n", (unsigned)held, (unsigned)ARRAY_LEN(g_at), (unsigned)nheld, (unsigned)g_at_fix,
	    (unsigned)g_at_cases, (unsigned)g_at_apart);
	expect(nheld == 0 && g_at_fix == g_at_cases && g_at_cases + g_at_apart == held * ARRAY_LEN(AT_WORD),
	       "persona attr table: every state of THE TABLE held by a class of omcid's model, every applied cell a fixpoint, the rest "
	       "counted apart");
	/* THE REFUSED FORMS (part O6d): a row over a class the model states per OLT, over one it states known false, over a derived
	 * class — each refused by name, nothing laid; and a second row over one attribute, of another word (a row states its
	 * attribute whole) */
	{
		static const u8 WHY[3] = { OMCID_RW_PER_OLT, OMCID_RW_MODEL_CLASS, OMCID_RW_MODEL_CLASS };
		static char rows[96];
		static struct rkv u[5];
		bool ok = true;
		const struct at_state *s0 = &g_at[1];   /* (restated, RW: r applies) */
		snprintf(rows, sizeof rows, "%u.1=r %u.1=r %u.1=r %u.%u=r %u.%u=absent", (unsigned)g_at_ref[0], (unsigned)g_at_ref[1],
			 (unsigned)g_at_ref[2], (unsigned)s0->cls, (unsigned)s0->n, (unsigned)s0->cls, (unsigned)s0->n);
		u[0] = (struct rkv){ "gpon.onu.persona", "u_t" };
		u[1] = (struct rkv){ "gpon.u_t", "profile" };
		u[2] = (struct rkv){ "gpon.u_t.base", "atab" };
		u[3] = (struct rkv){ "gpon.u_t.attr", rows };
		u[4] = (struct rkv)END;
		(void)at_load(false);
		rv(&a, u, NULL);
		for (u32 i = 0; i < 3u; i++) {
			ok = ok && a.prof.rows[OMNG_PROW_ATTR].state[i] == OMCID_CS_REFUSED && a.prof.rows[OMNG_PROW_ATTR].why[i] == WHY[i];
			SAY("  persona attr table: %s: %s\n", i == 0 ? "per OLT" : i == 1 ? "known false" : "derived",
			    omcid_profile_row_why(a.prof.rows[OMNG_PROW_ATTR].why[i]) ? omcid_profile_row_why(a.prof.rows[OMNG_PROW_ATTR].why[i])
			    : "(no reason)");
		}
		ok = ok && a.prof.rows[OMNG_PROW_ATTR].state[3] == OMCID_CS_APPLIED &&
		     a.prof.rows[OMNG_PROW_ATTR].state[4] == OMCID_CS_REFUSED && a.prof.rows[OMNG_PROW_ATTR].why[4] == OMCID_RW_TWICE &&
		     a.prof.nattr == 1;
		expect(ok, "persona attr table: a row over a class the model states per OLT, one it states known false and a derived "
		       "class are each refused by name (the model states that class per OLT / itself); a second row over one attribute "
		       "— another word — is refused (an earlier row already names it), the first applies");
	}
	/*@ ME 336 ON ITS SECOND LAYOUT (W1431 §2 (c)): by name, and with an owner's row over an attribute of that layout alone */
	for (u32 k = 0; k < 2u; k++) {
		const struct omcid_lib_class *fa, *fb;
		struct omcid_lib_class ta, tb;
		struct jv doc, cl, e;
		bool lay2 = false, ok;
		char path[40];
		(void)at_load(false);
		rv(&a, k ? row336 : by_name, NULL);
		sb_init(&sb, exp, sizeof exp);
		ok = omcid_profile_export(&a, &sb, why, sizeof why) == 0 && jv_strict(exp, (u32)strlen(exp), 16, true, &doc) &&
		     jv_get(doc, "model.classes", &cl);
		for (u32 i = 0; ok; i++) {
			snprintf(path, sizeof path, "%u", (unsigned)i);
			if (!jv_get(cl, path, &e))
				break;
			if (jv_get_s64(e, "class", -1) == 336)   /* (part O6i: the row's attribute HELD — its item kept, named unsupported) */
				lay2 = jv_get_s64(e, "layout", -1) == 2 && jv_get(e, "attrs", &doc) &&
				       jv_count(doc) == omcid_class_layout(336, 2u)->nattr &&
				       (!k || jv_get_s64(e, "unsupported.0", -1) == 11);
		}
		ok = ok && lay2 && to_local(exp) && at_load(true) && omcid_library_current()->nlocal == 1 &&
		     omcid_library_current()->local[0].loaded;
		if (ok) {
			static struct rkv u2[2];
			u2[0] = (struct rkv){ "gpon.onu.persona", g_xname };
			u2[1] = (struct rkv)END;
			rv(&b, u2, NULL);
			fa = omcid_prof_class_fact(&a.prof, 336, &ta);
			fb = omcid_prof_class_fact(&b.prof, 336, &tb);
			ok = str_eq(a.prof.key, b.prof.key) && str_eq(a.prof.model_key, b.prof.model_key) && fa && fb &&
			     omcid_layout_of(336, fa->def_on) == 2u && !at_fact_diff(336, fa, fb)[0] &&
			     (!k || a.prof.rows[OMNG_PROW_ATTR].state[0] == OMCID_CS_APPLIED);
		}
		snprintf(t, sizeof t, "persona attr table: ME 336 restated on its second layout%s — exported with layout 2 and that "
			 "layout's attributes, the installed copy the same profile (keys, the class fact on layout 2)",
			 k ? ", an owner's row over an attribute of that layout alone (336.11=absent: held, exported unsupported [11])" :
			 ", by name");
		if (!ok)
			SAY("  persona attr table: 336 %s: %s; layout 2 exported %s\n", k ? "row" : "by name", why[0] ? why : "-",
			    lay2 ? "yes" : "no");
		expect(ok, t);
	}
	/*@ `=absent` MOVES NO ANSWER (W1431 §0 4): the OLT's Get and Set of ME 278's attribute 3 (restated RW) made absent by the
	 * owner's row are answered as where the model itself leaves it out (atab2) */
	{
		u8 g1, s1, g2, s2, bset[3];
		(void)at_load(false);
		rv(&c, ab_row, NULL);
		fix(&c);
		set_be16(bset, 0x2000);
		bset[2] = 1;
		g1 = olt_get(278, 0xff00, 0x2000);
		s1 = olt(OMCI_ACT_SET, 278, 0xff00, bset, 3);
		fix_done();
		rv(&c, ab_model, NULL);
		fix(&c);
		g2 = olt_get(278, 0xff00, 0x2000);
		s2 = olt(OMCI_ACT_SET, 278, 0xff00, bset, 3);
		fix_done();
		SAY("  persona attr table: 278.3=absent: Get %u, Set %u; the model leaving it out: Get %u, Set %u\n", (unsigned)g1,
		    (unsigned)s1, (unsigned)g2, (unsigned)s2);
		expect(c.prof.base && str_eq(c.prof.base->name, "atab2") && g1 == g2 && s1 == s2 && s1 != OMCI_MR_OK,
		       "persona attr table: an owner's =absent row over a restated attribute moves no answer — the OLT's Get and Set "
		       "of it are answered as where the model itself leaves the attribute out (the Set refused)");
	}
	/* the class parser's `absent` setter is the RECORD's lack (a model's statement — an owner's row lays the
	 * held state, above). Its one caller is a bare entry's `absent` list, and the one thing of the attribute laid before it is
	 * the entry's `access` (the writability): a model document stating `access` and `absent` over one attribute — RW over 1, R
	 * over 2 — loads with neither side of the writability left over the absent ones, 3's (RW, not absent) kept */ /*@ W1334 part O6i / O6j */
	{
		static char doc[] = "{'format': 4, 'devices': [{'name': 'absacc', 'label': 'O6J absacc', 'evidence': 'model', "
				    "'mib': 'g010g_r.ini', 'classes': [{'class': 280, 'access': [{'n': 1, 'access': 'RW'}, {'n': 2, "
				    "'access': 'R'}, {'n': 3, 'access': 'RW'}], 'absent': [1, 2]}]}], 'families': [{'name': 'o6j', "
				    "'label': 'O6J', 'maker': 'M', 'software': 'st', 'maker_codes': ['MTHJ']}]}";
		const struct omcid_library *dl;
		const struct omcid_lib_class *f = NULL;
		u16 b1 = omci_attr_bit(1), b2 = omci_attr_bit(2), b3 = omci_attr_bit(3);
		for (char *q = doc; *q; q++)
			if (*q == '\'')
				*q = '"';
		dl = omcid_test_lib_load(doc, NULL, NULL, NULL);
		for (u32 i = 0; dl && dl->loaded && i < dl->n; i++)
			for (u32 k = 0; str_eq(dl->p[i].name, "absacc") && k < dl->p[i].nclasses; k++)
				if (dl->p[i].classes[k].cls.class_id == 280)
					f = &dl->p[i].classes[k];
		expect(f && (f->absent & (b1 | b2)) == (b1 | b2) && !((f->wr_on | f->wr_off) & (b1 | b2)) && (f->wr_on & b3) &&
		       !(f->absent & b3),
		       "persona attr table: a model document's bare entry stating access and absent over one attribute loads it "
		       "absent with no writability left (the absent setter's two clauses), another attribute's access kept");
	}
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_persona_attr_table);

/*@ ---- W1334 part O10: AN ATTRIBUTE ROW OVER A CLASS THE PROFILE'S OWN CLASS ROW HIDES (omcid_profile.c class_hides). THE TABLE,
 * on the product's resolve over atab: policy {none, unknown_class=4 — alone, with a Create's own word default | 0 —,
 * unknown_class=0} x class {one omcid models that no layer
 * states, 278 the model restates, a class the model states itself} x class row {absent, present} x attribute row {r, rw,
 * present, absent} x order {class first, attribute first}. Each cell against THE OLT'S VIEW — its Get and Set of the attribute,
 * whether the module stores the write, a Create's answer and the image it stores, whether the class is uploaded — and the
 * export -> import. The rule: an attribute row is
 * never applied (or `same`) while the OLT's Get of its class answers unknown ME; it is refused "the profile's own class row
 * hides that class" exactly where the policy answers such a class 4 and the class row states it absent, and there the OLT sees
 * what it sees with the class row alone; the class row's own verdict is the class row alone's; the two orders one verdict; every
 * exported cell a fixpoint. And THE MODEL'S ROWS: a class they give (synth_rows' 7) is uploaded whatever the set — a row over it
 * moves the upload, so it stays applied */
struct ch_out { u8 cs, cw, as, aw, get, set, kept, cr; u32 img; bool denied, fix, exported; };
static void ch_olt(const struct omcid_cfg *c, u16 cls, u8 n, u16 inst, struct ch_out *o)
{
	const struct me_attr *at = attr_of_n(omcid_class_layout(cls, 1u), n);
	u32 sz = at && at->size <= 16u ? at->size : 1u;
	const struct me_class *k = omcid_class_layout(cls, 1u);
	struct me *me;
	u8 b[2 + 16], cc[64];
	u32 cl = 0;
	fix(c);
	/* the OLT's Create of another instance (omcid's set-by-create attributes, each byte its place): its answer, the image stored */
	for (u8 i = 0; k && i < k->nattr; i++)
		if (k->sbc_mask & omci_attr_bit(k->attrs[i].number))
			cl += k->attrs[i].size;
	for (u32 i = 0; i < sizeof cc; i++)
		cc[i] = (u8)(i + 1u);
	o->cr = olt(OMCI_ACT_CREATE, cls, 2, cc, cl < sizeof cc ? cl : (u32)sizeof cc);
	o->img = 0;
	if ((me = mib_me_find(&M, cls, 2)) != NULL)
		for (u32 i = 0; i < OMCID_ME_DATA_MAX; i++)
			o->img = o->img * 31u + me->data[i] + 1u;
	if (cls != 278u)
		(void)mib_me_create(&M, cls, inst, NULL);
	o->get = olt_get(cls, inst, omci_attr_bit(n));
	set_be16(b, omci_attr_bit(n));
	memset(b + 2, 0, sz);
	b[1u + sz] = 1;
	o->set = olt(OMCI_ACT_SET, cls, inst, b, 2u + sz);
	o->kept = 0xee;
	if ((me = mib_me_find(&M, cls, inst)) && at)
		o->kept = me->data[at->offset + sz - 1u];   /* (the byte the Set wrote, as stored: 1 = carried out) */
	o->denied = omcid_persona_class_denied(cls);
	fix_done();
}
/* one configuration over atab: the policy item (NULL none), the class row and the attribute row (NULL none), in that order or the
 * other; *o its verdicts and the OLT's view, and (export) the export -> import a fixpoint */
static void ch_run(u16 cls, u8 n, u16 inst, const char *pol, const char *crow, const char *arow, bool class_first, bool export,
		   struct ch_out *o)
{
	static struct omcid_cfg a, b;
	static char exp[262144];
	static struct rkv u[7], u2[2];
	struct omcid_lib_class ta, tb;
	const struct omcid_lib_class *fa, *fb;
	const struct omcid_library *l;
	struct ch_out ob;
	char why[200];
	strbuf sb;
	u32 k = 3;
	memset(o, 0, sizeof *o);
	u[0] = (struct rkv){ "gpon.onu.persona", "u_t" };
	u[1] = (struct rkv){ "gpon.u_t", "profile" };
	u[2] = (struct rkv){ "gpon.u_t.base", "atab" };
	if (crow && class_first)
		u[k++] = (struct rkv){ "gpon.u_t.class", crow };
	if (arow)
		u[k++] = (struct rkv){ "gpon.u_t.attr", arow };
	if (crow && !class_first)
		u[k++] = (struct rkv){ "gpon.u_t.class", crow };
	if (pol)
		u[k++] = (struct rkv){ "gpon.u_t.policy", pol };
	u[k] = (struct rkv)END;
	if (!(l = at_load(false)) || !l->loaded)
		return;
	rv(&a, u, NULL);
	o->cs = a.prof.rows[OMNG_PROW_CLASS].state[0];
	o->cw = a.prof.rows[OMNG_PROW_CLASS].why[0];
	o->as = a.prof.rows[OMNG_PROW_ATTR].state[0];
	o->aw = a.prof.rows[OMNG_PROW_ATTR].why[0];
	ch_olt(&a, cls, n, inst, o);
	sb_init(&sb, exp, sizeof exp);
	if (!export || omcid_profile_export(&a, &sb, why, sizeof why) != 0 || !to_local(exp) || !(l = at_load(true)) || !l->loaded ||
	    l->nlocal != 1 || !l->local[0].loaded)
		return;
	o->exported = true;
	u2[0] = (struct rkv){ "gpon.onu.persona", g_xname };
	u2[1] = (struct rkv)END;
	rv(&b, u2, NULL);
	fa = omcid_prof_class_fact(&a.prof, cls, &ta);
	fb = omcid_prof_class_fact(&b.prof, cls, &tb);
	ch_olt(&b, cls, n, inst, &ob);
	o->fix = b.prof.base && b.prof.base->local && str_eq(a.prof.key, b.prof.key) && str_eq(a.prof.model_key, b.prof.model_key) &&
		 !at_fact_diff(cls, fa, fb)[0] && ob.get == o->get && ob.set == o->set && ob.kept == o->kept && ob.denied == o->denied &&
		 ob.cr == o->cr && ob.img == o->img;
	(void)at_load(false);
}
static const char *ch_st(u8 s)
{
	return s == OMCID_CS_APPLIED ? "applied" : s == OMCID_CS_SAME ? "same" : s == OMCID_CS_REFUSED ? "refused" : "unused";
}
/* synth_rows by name under unknown_class=4 (the compiled test library), with rows: is class cls uploaded, and its attribute mask */
static u16 ch_upload(const struct rkv *uci, u16 cls, u8 *as, u8 *aw)
{
	static struct omcid_cfg c;
	const struct me *x;
	struct mib *m;
	u16 mask = 0xffff;   /* (0xffff: the probe did not build) */
	omcid_test_lib_sweep();
	(void)omcid_library_refresh("src/presets/test/compiled/personas.json", "src/presets/test/lib_rows/persona/", NULL,
				    omcid_test_lib_read, NULL, NULL);
	rv(&c, uci, NULL);
	*as = c.prof.rows[OMNG_PROW_ATTR].state[0];
	*aw = c.prof.rows[OMNG_PROW_ATTR].why[0];
	omcid_profile_set(&c.prof);
	if (omcid_persona_get() && str_eq(omcid_persona_get()->name, "synth_rows") && omcid_test_cli_env("mibs/data_1v_8q.ini")) {
		m = omcid_test_cli_mib();
		(void)omcid_mib_origin(m, OMCID_ORIGIN_OLT);
		if ((x = mib_me_next(m, cls, NULL)) != NULL) {
			mask = 0;
			(void)mib_copy_ex(omcid_test_cli_ctx(), m);
			for (u32 i = 0; i < m->copy_num; i++) {
				const struct mib_copy_entry *e = mib_copy_at(m, i);
				if (e && e->class_id == cls && e->instance == x->instance)
					mask |= e->attr_mask;
			}
		}
		omcid_test_cli_env_end();
	}
	omcid_profile_set(NULL);
	omcid_olt_reset();
	omcid_test_lib_sweep();
	return mask;
}
static void t_persona_resolve_class_hides(void)
{
	static const char *const POL[] = { NULL, "unknown_class=4", "unknown_class=4 create_unknown_class=default",
					   "unknown_class=4 create_unknown_class=0", "unknown_class=0" }, *const CW[] = { "absent", "present" },
			  *const AW[] = { "r", "rw", "present", "absent" };
	struct at_state x = { AT_NONE, "", "", { "", "", "", "" }, 0, 0 };
	struct { const char *name; u16 cls; u8 n; u16 inst; } k[3];
	u32 cells = 0, hidden = 0, fixes = 0;
	char t[300];
	omcid_test_lib_sweep();
	if (!at_build()) {
		expect(false, "persona class hides: the synthetic library is written");
		return;
	}
	at_pick(&x, "RW", false);   /* (a class omcid models that atab does not state: an attribute the OLT reads and writes) */
	k[0].name = "a class no layer states";
	k[0].cls = x.cls, k[0].n = x.n, k[0].inst = 1;
	k[1].name = "278, the model restates it";
	k[1].cls = 278, k[1].n = 3, k[1].inst = 0xff00;
	k[2].name = "a class the model states itself";
	k[2].cls = g_at_ref[2], k[2].n = omcid_class_layout(g_at_ref[2], 1u)->attrs[0].number, k[2].inst = 1;
	for (u32 pi = 0; pi < ARRAY_LEN(POL); pi++)
		for (u32 ki = 0; ki < ARRAY_LEN(k); ki++)
			for (u32 ci = 0; ci < ARRAY_LEN(CW); ci++) {
				struct ch_out alone;
				char crow[16];
				snprintf(crow, sizeof crow, "%u=%s", (unsigned)k[ki].cls, CW[ci]);
				ch_run(k[ki].cls, k[ki].n, k[ki].inst, POL[pi], crow, NULL, true, false, &alone);
				for (u32 ai = 0; ai < ARRAY_LEN(AW); ai++) {
					struct ch_out o[2];
					char arow[24];
					bool hide = POL[pi] && POL[pi][14] == '4' && ci == 0;   /* (the rule's cells: the word 4, the class absent —
												   whatever a Create's own word) */
					snprintf(arow, sizeof arow, "%u.%u=%s", (unsigned)k[ki].cls, (unsigned)k[ki].n, AW[ai]);
					for (u32 ord = 0; ord < 2u; ord++) {
						bool in_force, refused_hidden, ok;
						ch_run(k[ki].cls, k[ki].n, k[ki].inst, POL[pi], crow, arow, ord == 0, true, &o[ord]);
						cells++;
						in_force = o[ord].as == OMCID_CS_APPLIED || o[ord].as == OMCID_CS_SAME;
						refused_hidden = o[ord].as == OMCID_CS_REFUSED && o[ord].aw == OMCID_RW_CLASS_HIDDEN;
						hidden += refused_hidden;
						fixes += o[ord].fix;
						ok = !(in_force && o[ord].get == OMCI_MR_UNKNOWN_ME) &&
						     refused_hidden == (hide && ki != 2u) &&   /* (the class the model states itself: refused by that first) */
						     (ki != 2u || (o[ord].as == OMCID_CS_REFUSED && o[ord].aw == OMCID_RW_MODEL_CLASS)) &&
						     (!refused_hidden || (o[ord].get == alone.get && o[ord].set == alone.set &&
									  o[ord].kept == alone.kept && o[ord].denied == alone.denied &&
									  o[ord].cr == alone.cr && o[ord].img == alone.img)) &&
						     o[ord].cs == alone.cs && o[ord].cw == alone.cw && o[ord].exported && o[ord].fix;
						snprintf(t, sizeof t, "persona class hides: %s × %s × %s %s × %s — the attribute row %s (%s), the OLT's "
							 "Get %u Set %u, stored %u, Create %u, uploaded %s; the class row %s; the export a fixpoint %s",
							 POL[pi] ? POL[pi] : "no policy", k[ki].name, crow, arow,
							 ord ? "attribute first" : "class first", ch_st(o[ord].as),
							 omcid_profile_row_why(o[ord].aw) ? omcid_profile_row_why(o[ord].aw) : "-",
							 (unsigned)o[ord].get, (unsigned)o[ord].set, (unsigned)o[ord].kept, (unsigned)o[ord].cr,
							 o[ord].denied ? "no" : "yes", ch_st(o[ord].cs), o[ord].fix ? "yes" : "NO");
						expect(ok, t);
					}
					snprintf(t, sizeof t, "persona class hides: %s × %s × %s %s — the two orders one verdict", POL[pi] ? POL[pi] :
						 "no policy", k[ki].name, crow, arow);
					expect(o[0].cs == o[1].cs && o[0].cw == o[1].cw && o[0].as == o[1].as && o[0].aw == o[1].aw, t);
				}
			}
	SAY("  persona class hides: %u cells, %u refused (the profile's own class row hides that class), %u fixpoints\n",
	    (unsigned)cells, (unsigned)hidden, (unsigned)fixes);
	expect(cells == 240u && hidden == 48u && fixes == cells,
	       "persona class hides: the table whole — 240 cells, the 48 of the word 4 over an absent class refused (whatever a Create's "
	       "own word), every one a fixpoint");
	omcid_test_lib_sweep();
	/* THE MODEL'S ROWS: synth_rows gives class 7 instances (a row states it) — uploaded under unknown_class=4 though no class set
	 * names it; the owner's 7=absent and 7.1=absent: the attribute row moves the upload, so it is not refused */
	{
		static const struct rkv cl[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_rows" },
						 { "gpon.u_t.policy", "unknown_class=4" }, { "gpon.u_t.class", "7=absent" }, END };
		static const struct rkv both[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.base", "synth_rows" },
						   { "gpon.u_t.policy", "unknown_class=4" }, { "gpon.u_t.class", "7=absent" },
						   { "gpon.u_t.attr", "7.1=absent" }, END };
		u8 as, aw, as0, aw0;
		u16 m0 = ch_upload(cl, 7, &as0, &aw0), m1 = ch_upload(both, 7, &as, &aw);
		SAY("  persona class hides: synth_rows 7 under unknown_class=4 — the class row alone uploads %04x, with 7.1=absent %04x "
		    "(the row %s)\n", (unsigned)m0, (unsigned)m1, ch_st(as));
		expect(m0 != 0xffff && m1 != 0xffff && (m0 & omci_attr_bit(1)) && !(m1 & omci_attr_bit(1)) && as == OMCID_CS_APPLIED,
		       "persona class hides: a class the model's rows give is uploaded whatever the set — the owner's attribute row over "
		       "it moves the upload (attribute 1 out of it) and stays applied, never refused by the class row");
	}
}
OMCID_UTEST(t_persona_resolve_class_hides);

/* the export's class entry of cls (exp: an export's text): *has_attrs = it restates (an `attrs` member), *bare = it states
 * `absent` / `present` lists; false when the export holds no entry of cls */
static bool at_exp_entry(const char *exp, u16 cls, bool *has_attrs, bool *bare)
{
	struct jv doc, cl, e, x;
	char path[16];
	if (!jv_strict(exp, (u32)strlen(exp), 16, true, &doc) || !jv_get(doc, "model.classes", &cl))
		return false;
	for (u32 i = 0;; i++) {
		snprintf(path, sizeof path, "%u", (unsigned)i);
		if (!jv_get(cl, path, &e))
			return false;
		if (jv_get_s64(e, "class", -1) == cls) {
			*has_attrs = jv_get(e, "attrs", &x);
			*bare = jv_get(e, "absent", &x) || jv_get(e, "present", &x);
			return true;
		}
	}
}
/* a
 * restatement no access word shows (g_at_ref[3]: two items, neither worded — part O6i: an owner's =absent keeps the word it hides,
 * so a restatement with no word is a model's statement, never a row's result) — (1) the row hiding the first applied, the fact
 * still a restatement, the attribute held with no word; (2) the export writes it as a restatement (`attrs`, no absent / present
 * lists), its installed copy loads as one and is the same profile; (3) A LATER ROW lays on the copy as on the original: the copy
 * as the base of a custom profile with `r` over the second attribute is the same profile (keys, the class fact, the form) as the
 * original with both rows, the item's word stated (laid as a restatement's, never a bare entry's writability) */ /*@ W1334 part O6h (the second reader's DEFECT 1; the coordinator's ruling: THE ENTRY'S FORM IS A MEMBER OF THE FACT) */
static void t_persona_attr_form(void)
{
	static struct omcid_cfg a, b, c, d;
	static char exp[262144], exp2[262144], r1[24], r2[48], why[200];
	static struct rkv u1[5], u2[5], ub[2], uc[5];
	const struct omcid_lib_class *fa, *fb, *fc, *fd;
	struct omcid_lib_class ta, tb, tc, td;
	u16 X;
	bool ok, attrs = false, bare = true, attrs2 = false, bare2 = true;
	strbuf sb;
	omcid_test_lib_sweep();
	if (!at_build() || !g_at_ref[3] || !g_at_form[0] || !g_at_form[1]) {
		expect(false, "persona attr form: the synthetic library holds the form case (a restatement of two attributes, neither "
		       "worded)");
		return;
	}
	X = g_at_ref[3];
	snprintf(r1, sizeof r1, "%u.%u=absent", (unsigned)X, (unsigned)g_at_form[0]);
	snprintf(r2, sizeof r2, "%u.%u=absent %u.%u=r", (unsigned)X, (unsigned)g_at_form[0], (unsigned)X, (unsigned)g_at_form[1]);
	u1[0] = (struct rkv){ "gpon.onu.persona", "u_t" };
	u1[1] = (struct rkv){ "gpon.u_t", "profile" };
	u1[2] = (struct rkv){ "gpon.u_t.base", "atab" };
	u1[3] = (struct rkv){ "gpon.u_t.attr", r1 };
	u1[4] = (struct rkv)END;
	memcpy(u2, u1, sizeof u2);
	u2[3] = (struct rkv){ "gpon.u_t.attr", r2 };
	(void)at_load(false);
	rv(&a, u1, NULL);
	fa = omcid_prof_class_fact(&a.prof, X, &ta);
	ok = a.prof.rows[OMNG_PROW_ATTR].state[0] == OMCID_CS_APPLIED && fa && fa->restated &&
	     (fa->unsupported & omci_attr_bit(g_at_form[0])) && !(fa->sbc_on | fa->sbc_off);
	expect(ok, "persona attr form: the row hides an attribute of a restatement no word shows — applied, the fact keeps its form "
	       "(a restatement) and the attribute HELD (part O6i)");
	sb_init(&sb, exp, sizeof exp);
	ok = omcid_profile_export(&a, &sb, why, sizeof why) == 0 && at_exp_entry(exp, X, &attrs, &bare);
	expect(ok && attrs && !bare, "persona attr form: the export writes that class as a restatement (attrs; no absent / present "
	       "list — the form of a bare entry)");
	ok = ok && to_local(exp) && at_load(true) && omcid_library_current()->nlocal == 1 && omcid_library_current()->local[0].loaded;
	if (ok) {
		ub[0] = (struct rkv){ "gpon.onu.persona", g_xname };
		ub[1] = (struct rkv)END;
		rv(&b, ub, NULL);
		fb = omcid_prof_class_fact(&b.prof, X, &tb);
		ok = fb && fb->restated && str_eq(a.prof.key, b.prof.key) && !at_fact_diff(X, fa, fb)[0];
		/* the copy exported again: still a restatement (the copy of a copy) */
		sb_init(&sb, exp2, sizeof exp2);
		ok = ok && omcid_profile_export(&b, &sb, why, sizeof why) == 0 && at_exp_entry(exp2, X, &attrs2, &bare2) && attrs2 &&
		     !bare2;
		/* A LATER ROW: the copy as a custom profile's base, `r` over the unworded attribute — against the original with both */
		uc[0] = (struct rkv){ "gpon.onu.persona", "u_c" };
		uc[1] = (struct rkv){ "gpon.u_c", "profile" };
		uc[2] = (struct rkv){ "gpon.u_c.base", g_xname };
		snprintf(r1, sizeof r1, "%u.%u=r", (unsigned)X, (unsigned)g_at_form[1]);
		uc[3] = (struct rkv){ "gpon.u_c.attr", r1 };
		uc[4] = (struct rkv)END;
		rv(&c, uc, NULL);
		rv(&d, u2, NULL);
		fc = omcid_prof_class_fact(&c.prof, X, &tc);
		fd = omcid_prof_class_fact(&d.prof, X, &td);
		SAY("  persona attr form: the copy %s, its export %s; a later row over the copy: %s, over the original: %s; keys %s\n",
		    fb && fb->restated ? "a restatement" : "NOT a restatement", attrs2 && !bare2 ? "a restatement" : "NOT a restatement",
		    c.prof.rows[OMNG_PROW_ATTR].state[0] == OMCID_CS_APPLIED ? "applied" : "not applied",
		    d.prof.rows[OMNG_PROW_ATTR].state[1] == OMCID_CS_APPLIED ? "applied" : "not applied",
		    str_eq(c.prof.key, d.prof.key) ? "equal" : "DIFFER");
		ok = ok && c.prof.rows[OMNG_PROW_ATTR].state[0] == OMCID_CS_APPLIED &&
		     d.prof.rows[OMNG_PROW_ATTR].state[1] == OMCID_CS_APPLIED && fc && fd && fc->restated && fd->restated &&
		     !at_fact_diff(X, fc, fd)[0] && str_eq(c.prof.key, d.prof.key) &&
		     ((fd->sbc_on | fd->sbc_off) & omci_attr_bit(g_at_form[1]));   /* (laid as a restatement's item: its word stated) */
	}
	expect(ok, "persona attr form: the installed copy is a restatement, the same profile; exported again it is still one; and a "
	       "later row lays on the copy as on the original (the same profile and class fact), as a restatement's item");
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_persona_attr_form);

/*@ W1334 part O6h (the second reader's DEFECT 2, its case c1: ME 311 attribute 6, which omcid's model gates by OMCC version — not
 * valid at the fixture's 0xA0): `r` / `rw` state the attribute WHOLE — the OLT reads it, so a row over a class no layer states
 * (none) makes it PRESENT: THE attribute-validity rule (omcid_mib.c omcid_attr_valid: the OLT's Get / Set / Get-next and the MIB
 * upload read it) holds it valid at 0xA0, where by name it does not; and a
 * second row over the attribute, of either order (present then rw, rw then present), is refused — one row an attribute */
static void t_persona_attr_present(void)
{
	static struct omcid_cfg a;
	static const struct rkv by_name[] = { { "gpon.onu.persona", "atab" }, END };
	static const char *const ROWS[3] = { "311.6=rw", "311.6=present 311.6=rw", "311.6=rw 311.6=present" };
	static struct rkv u[5];
	const struct omcid_lib_class *f;
	struct omcid_lib_class t;
	bool g0 = true, g1 = false, ok = true;
	omcid_test_lib_sweep();
	if (!at_build()) {
		expect(false, "persona attr present: the synthetic library is written");
		return;
	}
	(void)at_load(false);
	rv(&a, by_name, NULL);
	if (omcid_prof_lib_class(&a.prof, 311)) {
		expect(false, "persona attr present: the synthetic model states no entry of ME 311 (its form here is none)");
		return;
	}
	fix(&a);
	g0 = omcid_attr_valid(&C, 311, 6);
	fix_done();
	for (u32 k = 0; k < 3u; k++) {
		u[0] = (struct rkv){ "gpon.onu.persona", "u_t" };
		u[1] = (struct rkv){ "gpon.u_t", "profile" };
		u[2] = (struct rkv){ "gpon.u_t.base", "atab" };
		u[3] = (struct rkv){ "gpon.u_t.attr", ROWS[k] };
		u[4] = (struct rkv)END;
		rv(&a, u, NULL);
		f = omcid_prof_class_fact(&a.prof, 311, &t);
		if (k == 0) {
			ok = a.prof.rows[OMNG_PROW_ATTR].state[0] == OMCID_CS_APPLIED && f && (f->present & 0x0400) &&
			     (f->wr_on & 0x0400) && !(f->absent & 0x0400);
			fix(&a);
			g1 = omcid_attr_valid(&C, 311, 6);
			fix_done();
			SAY("  persona attr present: 311.6=rw: %s, the fact %s; valid for the OLT at 0xA0: %s (by name %s)\n",
			    a.prof.rows[OMNG_PROW_ATTR].state[0] == OMCID_CS_APPLIED ? "applied" : "not applied",
			    f && (f->present & 0x0400) ? "present" : "NOT present", g1 ? "yes" : "no", g0 ? "yes" : "no");
			expect(ok && g1 && !g0, "persona attr present: rw over an attribute of a class no layer states makes it present "
			       "and writable — valid for the OLT at the OMCC version where by name it is not");
		} else {
			bool two = a.prof.rows[OMNG_PROW_ATTR].state[0] == OMCID_CS_APPLIED &&
				   a.prof.rows[OMNG_PROW_ATTR].state[1] == OMCID_CS_REFUSED &&
				   a.prof.rows[OMNG_PROW_ATTR].why[1] == OMCID_RW_TWICE && a.prof.nattr == 1 && f && (f->present & 0x0400);
			expect(two, k == 1 ? "persona attr present: present, then rw over the same attribute — the first applied, the "
			       "second refused (an earlier row already names it)" : "persona attr present: rw, then present over the same "
			       "attribute — the first applied, the second refused");
		}
	}
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_persona_attr_present);

/*@ W1334 part O6h (the ruling on BLOCKER 1: ONE FACT FOR EVERY READER): the class's initial image (omcid_persona_image_lay — an
 * OLT's Create, a row's instance, a module-made companion) is laid from the class fact WITH the owner's rows, the fact the key,
 * the export and the Create's layout read. W1334 part O6i (W1434 §5.2): an `=absent` row HIDES and keeps — its attribute's
 * NON-ZERO default is laid with the row as by name (laid over a base of 0xff bytes here, so a default laid or not is told apart),
 * and the entry's other default both ways */
static void t_persona_attr_image(void)
{
	static struct omcid_cfg a;
	static const struct rkv by_name[] = { { "gpon.onu.persona", "atab" }, END };
	static struct rkv u[5];
	static char row[24];
	static u8 img[2][OMCID_ME_DATA_MAX];
	const struct at_state *s = NULL;
	const struct me_class *k;
	const struct me_attr *at = NULL, *ot = NULL;
	u16 laid[2] = { 0, 0 };
	omcid_test_lib_sweep();
	if (!at_build()) {
		expect(false, "persona attr image: the synthetic library is written");
		return;
	}
	for (u32 i = 0; i < ARRAY_LEN(g_at) && !s; i++)
		if (g_at[i].form == AT_RESTATED && str_eq(g_at[i].state, "defaults") && g_at[i].cls)
			s = &g_at[i];
	k = s ? omcid_class_layout(s->cls, 1u) : NULL;
	at = k ? attr_of_n(k, s->n) : NULL;
	ot = k && at ? attr_of_n(k, at_other(k, s->n)) : NULL;
	if (!at || !ot) {
		expect(false, "persona attr image: the state `defaults` is held (a restated class, its attribute and the other)");
		return;
	}
	(void)at_load(false);
	snprintf(row, sizeof row, "%u.%u=absent", (unsigned)s->cls, (unsigned)s->n);
	u[0] = (struct rkv){ "gpon.onu.persona", "u_t" };
	u[1] = (struct rkv){ "gpon.u_t", "profile" };
	u[2] = (struct rkv){ "gpon.u_t.base", "atab" };
	u[3] = (struct rkv){ "gpon.u_t.attr", row };
	u[4] = (struct rkv)END;
	for (u32 w = 0; w < 2u; w++) {
		rv(&a, w ? u : by_name, NULL);
		fix(&a);
		memset(img[w], 0xff, sizeof img[w]);
		laid[w] = omcid_persona_image_lay(k, s->cls, 1, 0, img[w]);
		fix_done();
	}
	SAY("  persona attr image: %s: by name %s laid (attribute %u: %02x), with the row %s laid (%02x)\n", row,
	    (laid[0] & omci_attr_bit(s->n)) ? "is" : "NOT", (unsigned)s->n, img[0][at->offset],
	    (laid[1] & omci_attr_bit(s->n)) ? "is" : "NOT", img[1][at->offset]);
	expect(a.prof.rows[OMNG_PROW_ATTR].state[0] == OMCID_CS_APPLIED && (laid[0] & omci_attr_bit(s->n)) &&
	       img[0][at->offset] == 0x01 && (laid[1] & omci_attr_bit(s->n)) && img[1][at->offset] == 0x01 &&
	       (laid[0] & omci_attr_bit(ot->number)) && (laid[1] & omci_attr_bit(ot->number)) && img[1][ot->offset] == 0x01 &&
	       !memcmp(img[0], img[1], sizeof img[0]),
	       "persona attr image: the image is laid from the class fact with the owner's rows — the non-zero default of the "
	       "attribute an applied =absent row hides IS laid, as by name (the whole image the same), the entry's other default too");
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_persona_attr_image);

/* the export is LOUD where a class fact holds an access no word of the class parser's ACCESS table says —
 * planted here (a restatement's attribute made set-by-create alone: no setter lays it) the export is refused by name; and THE
 * SCAN: every class entry of every device of the shipped library — a restatement's stated items, a class of its own's
 * attributes — has a word (the second reader's sweep: none had none) */ /*@ W1334 part O6h (N3) */
static void t_persona_export_unworded(void)
{
	static struct omcid_cfg a;
	static char exp[262144], why[200], want[96];
	static const struct rkv by_name[] = { { "gpon.onu.persona", "atab" }, END };
	const struct omcid_library *l;
	struct omcid_lib_class *lc, keep;
	u32 scanned = 0, none = 0;
	const struct at_state *s = &g_at[1];   /* (restated, RW) */
	u16 bit;
	strbuf sb;
	int rc;
	omcid_test_lib_sweep();
	if (!at_build() || !s->cls) {
		expect(false, "persona export unworded: the synthetic library is written");
		return;
	}
	(void)at_load(false);
	rv(&a, by_name, NULL);
	lc = (struct omcid_lib_class *)omcid_prof_lib_class(&a.prof, s->cls);   /* (a test's plant, restored below) */
	if (!lc) {
		expect(false, "persona export unworded: the restated entry is the profile's");
		return;
	}
	keep = *lc;
	bit = omci_attr_bit(s->n);
	lc->sbc_on |= bit;
	lc->sbc_off &= (u16)~bit;
	lc->rd_off |= bit;
	lc->rd_on &= (u16)~bit;
	lc->wr_on &= (u16)~bit;
	lc->wr_off |= bit;
	sb_init(&sb, exp, sizeof exp);
	rc = omcid_profile_export(&a, &sb, why, sizeof why);
	*lc = keep;
	snprintf(want, sizeof want, "class %u attribute %u has an access no class entry can state", (unsigned)s->cls, (unsigned)s->n);
	SAY("  persona export unworded: rc %d, %s\n", rc, why[0] ? why : "-");
	expect(rc != 0 && strstr(why, want) != NULL, "persona export unworded: an attribute set by create alone (no word says it) "
	       "refuses the export by name — never written without its word");
	sb_init(&sb, exp, sizeof exp);
	expect(omcid_profile_export(&a, &sb, why, sizeof why) == 0, "persona export unworded: the fact restored, the export is "
	       "written");
	/* THE SCAN (the shipped library: every device's class entries) */
	omcid_test_lib_sweep();
	l = omcid_test_lib_load(NULL, NULL, NULL, NULL);
	for (u32 i = 0; l && i < l->n; i++) {
		static char aw[OMCID_LIB_WHY_MAX];
		const struct omcid_persona *q = omcid_library_attach(&l->p[i], aw, sizeof aw);   /* (its OEM table merged) */
		if (!q)
			q = &l->p[i];
		for (u32 k = 0; k < q->nclasses; k++) {
			const struct omcid_lib_class *e = &q->classes[k];
			const struct me_class *ck = &e->cls;
			for (u8 n = 1; e->restated && n <= 16u; n++) {
				u16 b = omci_attr_bit(n);
				if (!(e->present & b) || !((e->sbc_on | e->sbc_off) & b))
					continue;
				scanned++;
				none += omcid_library_access_index(!(e->rd_off & b), (e->wr_on & b) != 0, (e->sbc_on & b) != 0) < 0;
			}
			for (u8 j = 0; ck->attrs && !e->added && j < ck->nattr; j++) {
				scanned++;
				none += omcid_library_access_index(ck->attrs[j].readable != 0, ck->attrs[j].writable != 0,
								   (ck->sbc_mask & omci_attr_bit(ck->attrs[j].number)) != 0) < 0;
			}
		}
	}
	SAY("  persona export unworded: the shipped library: %u attributes with a word stated, %u with an access no word says\n",
	    (unsigned)scanned, (unsigned)none);
	expect(l && l->loaded && scanned > 1000u && none == 0, "persona export unworded: every attribute the shipped library's class "
	       "entries state an access for has a word of the ACCESS table (the scan reads more than a thousand)");
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_persona_export_unworded);
