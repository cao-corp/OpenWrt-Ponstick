/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test_unsupported.c — A CLASS'S RECORD IS ITS LAYOUT; ITS SUPPORT IS A SECOND STATEMENT (W1334 part M31, W1434 §1).
 * A stock ONT's class record registers attributes its Get, Set and upload do not reach (a support word outside its stack's
 * defined ones) and still parses a Create's content over every set-by-create attribute it registers (CIG's MecMgr:
 * omci_GetOltAccAttrSet(idx, 4), the OLT access alone). The class entry names them `unsupported` [n…]: FOR THE OLT as `absent`,
 * HELD for the module — its storage, its default, its place in a Create's content. Every check is named "request layout:
 * unsupported …" (cli_mutants.py's REQ group: make test-omcid-request-mutants), one synthetic library, EVERY entry form:
 *   t_request_unsupported_forms  a restatement of omcid's ME 280 (unsupported [7]: the egress marking), a class of its own 65021 (unsupported
 *                                [2]) and a bare entry of ME 280 (unsupported [7]): in each the OLT's Create CARRIES the held
 *                                attribute (its bytes consumed, the later ones read at their places: the content stored as sent), a Get of it
 *                                answers as a Get of an attribute the record LACKS does (the twin device's `absent` [7]), a Set
 *                                of it 9, the accessor leaves it out of the upload and of the defined set, its default is in the
 *                                class's image (the restatement's and the class of its own's); C1b's case beside it: the twin's
 *                                `absent` [7] — the record lacks it — carries 19 bytes (the egress marking never filled, 8 read from byte 18)
 *   t_request_unsupported_key    two models that differ ONLY in `unsupported` [7] against `absent` [7] (a bare entry: no word,
 *                                no default) have different keys; two twins that differ in nothing but their names the same key
 *   t_request_unsupported_export the export writes the list in every form (the restatement's item with its word, the class of
 *                                its own's attribute, the bare entry's list beside no `absent`), and THE loader takes it again
 *                                (that the import is the same fact is the round trip's: tools/corpus/profile_roundtrip.py)
 * part M31 (1b) — the second reader's findings:
 *   t_request_unsupported_forms  also: a Get of the held attribute — the WHOLE answer byte-equal to the absent twin's (no byte of
 *                                its stored value); the owner's read-out (meadg) reads a held attribute in every form
 *   t_request_unsupported_messages  a held attribute never makes a class of its own take a Set or a Get next
 *   t_request_unsupported_rows   an owner's present / r / rw row over a held attribute: the fact shown (out of absent and of
 *                                unsupported), the export writes no `unsupported` of it and the loader takes it again
 * part O6i (W1434 §5.2) — AN OWNER'S `=absent` HIDES, IT NEVER UNMAKES:
 *   t_request_unsupported_owner_absent  the row over a shown set-by-create attribute (a restatement with a non-zero default, a
 *                                bare entry, a class no layer states) lays the held state: against the device by name, the
 *                                OLT's Create stored and THE DRIVER'S REQUESTS the same, the default in the image; for the OLT
 *                                as absent (the Get as the absent twin's, a Set 9, out of the upload); over a held one `same`;
 *                                a second row over the attribute refused
 *   t_request_unsupported_owner_layout  THE LAYOUT SEAM: a row over ME 336 judged and laid on the layout the module registers
 *                                under the configuration's run (the owner's 164, the command line's -o 164: the second; 160:
 *                                the first — the second layout's attribute refused), the export naming it */
#include "omcid_test.h"
#include "omcid_persona.h"
#include "omcid_library.h"
#include "omcid_ubusapi.h"   /* omcid_mib_origin: the requests are the OLT's */
#include "omcid_config.h"    /* a configuration naming a synthetic model, its export */
#include "omcid_profile.h"
#include "omcid_alarm.h"     /* part O6j: the internal write and its AVC */
#include "omcid_equip.h"     /* part O6j: the OMCC version in force / told (omcid_omcc_version_set / _of) */
#include "omcid_rbjson.h"    /* part O6j: the persona document's omcc row */
#include "json/json.h"
#include "str/str.h"
#include "../../common/omng_prof_rows.h"   /* OMNG_PROW_ATTR: an owner's attribute row (part M31 (1b)) */
#include <stdio.h>
#include <string.h>

#define UN "request layout: unsupported "
#define UN_DIR "M31LIB/"

/* the library: un1 — a restatement of 280 (unsupported [7]: the egress marking, its default non-zero) and a class of its own
 * 65021 (1 / 2 / 3, 2 unsupported, its default non-zero); un2 — a bare entry of 280, unsupported [7]; ab2 — the bare entry's twin
 * with absent [7] and 65021 without 2 (the record LACKS it: C1b — the egress marking, so the twin's Create of 19 bytes stays one
 * the module carries out: its meter type, read one byte early, is a valid word too); un2b — un2 under another name (the key's
 * control; ab2k: un2's twin with absent [7], nothing else — the key's pair); un3 / ab3 (part M31 (1b)): classes of their own whose only writable or table attribute is held, and their twins
 * without it. Template devices (the G-010G-R's MIB text: its classes of its own register) */
#define UN_280_ATTRS "[{'n': 1, 'size': 4, 'access': 'RWS'}, {'n': 2, 'size': 4, 'access': 'RWS'}, {'n': 3, 'size': 4, " \
	"'access': 'RWS'}, {'n': 4, 'size': 4, 'access': 'RWS'}, {'n': 5, 'size': 1, 'access': 'RWS'}, {'n': 6, 'size': 1, " \
	"'access': 'RWS'}, {'n': 7, 'size': 1, 'access': 'RWS'}, {'n': 8, 'size': 1, 'access': 'RWS'}]"
#define UN_DEV(name, cls) "{'name': '" name "', 'label': 'M31 " name "', 'evidence': 'model', 'mib': 'g010g_r.ini', " \
	"'classes': [" cls "]}"
static const char UN_LIB[] = "{'format': 4, 'devices': ["
	UN_DEV("un1", "{'class': 280, 'attrs': " UN_280_ATTRS ", 'unsupported': [7], 'defaults': [{'n': 7, 'hex': '01'}]}, "
	       "{'class': 65021, 'attrs': [{'n': 1, 'size': 1, 'access': 'RWS'}, {'n': 2, 'size': 2, 'access': 'RWS'}, {'n': 3, "
	       "'size': 2, 'access': 'RWS'}], 'creatable': true, 'unsupported': [2], 'defaults': [{'n': 2, 'hex': '5a5a'}]}") ", "
	UN_DEV("un2", "{'class': 280, 'unsupported': [7]}") ", "
	UN_DEV("un2b", "{'class': 280, 'unsupported': [7]}") ", "
	UN_DEV("ab2k", "{'class': 280, 'absent': [7]}") ", "
	UN_DEV("ab2", "{'class': 280, 'absent': [7]}, {'class': 65021, 'attrs': [{'n': 1, 'size': 1, 'access': 'RWS'}, {'n': 3, "
	       "'size': 2, 'access': 'RWS'}], 'creatable': true}") ", "
	/* part M31 (1b): classes of their own whose ONLY writable attribute (65022) or only table (65023) is held, and their twins
	 * without it: the held one never makes the class take a message (Set, Get next) */
	UN_DEV("un3", "{'class': 65022, 'attrs': [{'n': 1, 'size': 1, 'access': 'RS'}, {'n': 2, 'size': 1, 'access': 'RWS'}], "
	       "'creatable': true, 'unsupported': [2]}, {'class': 65023, 'attrs': [{'n': 1, 'size': 1, 'access': 'RS'}, {'n': 2, "
	       "'size': 4, 'access': 'RW', 'table': true}], 'creatable': true, 'unsupported': [2]}") ", "
	UN_DEV("ab3", "{'class': 65022, 'attrs': [{'n': 1, 'size': 1, 'access': 'RS'}], 'creatable': true}, {'class': 65023, "
	       "'attrs': [{'n': 1, 'size': 1, 'access': 'RS'}], 'creatable': true}") ", "
	/* part O6i: ME 280 SHOWN whole — a restatement with a non-zero default at the egress marking (ow1), a bare entry stating
	 * another attribute (ow2): an owner's `=absent` over 7 against each by name (and ab3: no entry of 280, the none form) */
	UN_DEV("ow1", "{'class': 280, 'attrs': " UN_280_ATTRS ", 'defaults': [{'n': 7, 'hex': '01'}]}") ", "
	UN_DEV("ow2", "{'class': 280, 'access': [{'n': 1, 'access': 'RW'}]}") ", "
	/* part O6j: the PPTP UNI's operational state (11.6, AVC-flagged) the model holds unsupported (av1) / its record lacks (av2) */
	UN_DEV("av1", "{'class': 11, 'unsupported': [6]}") ", "
	UN_DEV("av2", "{'class': 11, 'absent': [6]}")
	"], 'families': [{'name': 'm31', 'label': 'M31', 'maker': 'M', 'software': 'st', 'maker_codes': ['MTHI']}]}";

static char g_un_lib[sizeof UN_LIB];
static const struct omcid_library *un_load(void)
{
	memcpy(g_un_lib, UN_LIB, sizeof UN_LIB);
	for (char *q = g_un_lib; *q; q++)
		if (*q == '\'')
			*q = '"';
	omcid_test_lib_sweep();
	return omcid_test_lib_load(g_un_lib, NULL, NULL, NULL);
}
static const struct omcid_persona *un_in(const struct omcid_library *l, const char *name)
{
	for (u32 i = 0; l && i < l->n; i++)
		if (str_eq(l->p[i].name, name))
			return &l->p[i];
	return NULL;
}

/* the daemon environment under p (its own MIB text), OLT frames; one OLT request (a mask first for every action but Create) */
static u16 g_un_tci = 0x5900;
static struct omci_msg g_un_r;
static u8 g_un_rsp[OMCI_FRAME_MAX];
static bool un_env(const struct omcid_persona *p)
{
	omcid_test_persona_set(p);
	if (!p || !p->mib || !omcid_test_cli_env_text(p->mib, p->mib_len, 160u)) {
		omcid_test_persona_set(NULL);
		return false;
	}
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	return true;
}
static void un_end(void)
{
	omcid_test_cli_env_end();
	omcid_test_persona_set(NULL);
}
static u8 un_req(u8 act, u16 cls, u16 inst, u16 mask, const u8 *v, u32 nv)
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
	memset(&g_un_r, 0, sizeof g_un_r);
	return xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), g_un_tci++, act, cls, inst, c, n, g_un_rsp, &g_un_r) == 0 &&
	       g_un_r.content_len ? g_un_r.content[0] : 0xff;
}

static const struct me_attr *un_attr(const struct me_class *k, u8 n)
{
	for (u8 i = 0; k && i < k->nattr; i++)
		if (k->attrs[i].number == n)
			return &k->attrs[i];
	return NULL;
}

/* what one class of a device answers: the Create (its result and the bytes stored), a Get of attribute n (result, attribute mask,
 * the optional / execution masks: the answer's last four bytes), a Set of n, the accessor's view with the MIB, the fact's default
 * bytes at n's offset of the entry's layout */
struct un_run {
	bool env, made;
	u8 cr, get[3], getx[4], set, gall[OMCI_BASELINE_CONTENT];
	u32 glen;
	bool ro_ok;
	u8 data[24];
	struct omcid_attr_shown sh;
	u16 lay;
	bool def;
	u8 defv[4];
};
static void un_class(const struct omcid_persona *d, u16 cls, const u8 *c, u32 nc, u8 n, struct un_run *o)
{
	const struct me *m;
	const struct omcid_lib_class *lc;
	u8 v[4] = { 0x77, 0x77, 0x77, 0x77 };
	memset(o, 0, sizeof *o);
	memset(o->get, 0xee, sizeof o->get);
	memset(o->getx, 0xee, sizeof o->getx);
	o->cr = o->set = 0xee;
	o->env = un_env(d);
	if (!o->env)
		return;
	o->cr = un_req(OMCI_ACT_CREATE, cls, 1, 0, c, nc);
	m = mib_me_find(omcid_test_cli_mib(), cls, 1);
	o->made = m != NULL;
	if (m) {
		memcpy(o->data, m->data, sizeof o->data);
		o->lay = dp_sbc_layout(m->cls);
		omcid_attr_shown(omcid_test_cli_mib(), m->cls, n, &o->sh);
	}
	o->get[0] = un_req(OMCI_ACT_GET, cls, 1, omci_attr_bit(n), NULL, 0);
	o->get[1] = g_un_r.content_len >= 3 ? g_un_r.content[1] : 0xee;
	o->get[2] = g_un_r.content_len >= 3 ? g_un_r.content[2] : 0xee;
	memcpy(o->getx, g_un_r.content_len >= 4 ? g_un_r.content + g_un_r.content_len - 4 : (const u8 *)"\xee\xee\xee\xee", 4);
	o->glen = g_un_r.content_len <= sizeof o->gall ? g_un_r.content_len : 0u;
	memcpy(o->gall, g_un_r.content, o->glen);
	{
		char rq[40];
		snprintf(rq, sizeof rq, "meadg %u 1 %u\n", (unsigned)cls, (unsigned)n);
		o->ro_ok = str_startswith(omcid_test_cli_req(rq), "errorcode=0");
	}
	o->set = un_req(OMCI_ACT_SET, cls, 1, omci_attr_bit(n), v, m && un_attr(m->cls, n) ? un_attr(m->cls, n)->size : 1u);
	lc = omcid_persona_class_fact(cls);
	o->def = false;
	if (lc && lc->def && lc->def_on && (lc->def_mask & omci_attr_bit(n))) {
		const struct me_attr *a = un_attr(lc->def_on, n);
		if (a && a->size <= sizeof o->defv) {
			memcpy(o->defv, lc->def + a->offset, a->size);
			o->def = true;
		}
	}
	un_end();
}

static void t_request_unsupported_forms(void)
{
	static const u8 hex_01[1] = { 0x01 }, hex_5a[2] = { 0x5a, 0x5a };
	const struct omcid_library *l = un_load();
	const struct omcid_persona *un1 = un_in(l, "un1"), *un2 = un_in(l, "un2"), *ab2 = un_in(l, "ab2");
	u8 c[20], c3[5] = { 0x11, 0x22, 0x33, 0x44, 0x55 };
	struct un_run rs, ro, rb, ra, rao;
	set_be32(c, 1000000); set_be32(c + 4, 2000000); set_be32(c + 8, 3000); set_be32(c + 12, 4000);
	c[16] = 0; c[17] = 2; c[18] = 2; c[19] = 1;   /* (valid words both ways: the twin's meter type reads 7's byte, 0-2) */
	if (!un1 || !un2 || !ab2) {
		expect(0, UN "forms: the synthetic library loads (every entry form with `unsupported`)");
		if (l && !l->loaded)
			SAY("  " UN "forms: %s\n", l->error);
		omcid_test_lib_sweep();
		return;
	}
	un_class(un1, 280, c, sizeof c, 7, &rs);
	un_class(un1, 65021, c3, sizeof c3, 2, &ro);
	un_class(un2, 280, c, sizeof c, 7, &rb);
	un_class(ab2, 280, c, sizeof c, 7, &ra);
	un_class(ab2, 65021, c3, 3, 2, &rao);   /* (the class of its own's twin: 1 and 3 alone) */
	expect(rs.env && ro.env && rb.env && ra.env, UN "forms: each device's MIB builds from its template");
	/* THE CREATE CARRIES IT: attribute 2's bytes consumed, 3 and on read at their places — the content stored as sent */
	expect(rs.cr == OMCI_MR_OK && rs.made && !memcmp(rs.data, c, 20) && (rs.lay & 0x0200),
	       UN "forms: a restatement (280, unsupported [7]) — the Create carries the egress marking: all 20 bytes stored as sent");
	expect(ro.cr == OMCI_MR_OK && ro.made && !memcmp(ro.data, c3, 5) && (ro.lay & 0x4000),
	       UN "forms: a class of its own (65021, unsupported [2]) — the Create carries 2: its 5 bytes stored as sent");
	expect(rb.cr == OMCI_MR_OK && rb.made && !memcmp(rb.data, c, 20) && (rb.lay & 0x0200),
	       UN "forms: a bare entry (280, unsupported [7]) — the Create carries the egress marking: all 20 bytes stored as sent");
	/* C1b's case, unchanged: an attribute the record LACKS (absent [7]) is in no Create — 8 read from the content's byte 18 */
	expect(ra.cr == OMCI_MR_OK && ra.made && !memcmp(ra.data, c, 18) && !ra.data[18] && ra.data[19] == c[18] &&
	       !(ra.lay & 0x0200),
	       UN "forms: the twin's absent [7] (the record lacks it) — the Create carries 19 bytes, the egress marking never filled (C1b)");
	/* FOR THE OLT AS ABSENT: a Get answers as a Get of an attribute the record lacks, a Set 9, the upload leaves it out */
	expect(rs.get[0] == ra.get[0] && rb.get[0] == ra.get[0] && !memcmp(rs.get + 1, ra.get + 1, 2) &&
	       !memcmp(rb.get + 1, ra.get + 1, 2) && !memcmp(rs.getx, ra.getx, 4) && !memcmp(rb.getx, ra.getx, 4) &&
	       !(rs.get[1] & 0x02) && ra.get[0] != OMCI_MR_OK,
	       UN "forms: a Get of the held attribute answers as a Get of one the record lacks (result, attribute, optional and "
	       "execution masks) — restatement and bare entry");
	expect(ro.get[0] != OMCI_MR_OK && !(ro.get[1] & 0x40),
	       UN "forms: a Get of the class of its own's held attribute does not return it (as an undefined attribute)");
	/* part M31 (1b): THE WHOLE ANSWER — no byte of a held attribute (its stored value non-zero: the restatement's 02, the class
	 * of its own's 2233) where the absent twin's answer has none */
	expect(rs.data[18] && rs.glen && rs.glen == ra.glen && !memcmp(rs.gall, ra.gall, rs.glen) && rb.glen == ra.glen &&
	       !memcmp(rb.gall, ra.gall, rb.glen),
	       UN "forms: a Get of the held attribute — the whole answer byte-equal to the absent twin's (restatement, bare entry)");
	expect(ro.data[1] && ro.glen && ro.glen == rao.glen && !memcmp(ro.gall, rao.gall, ro.glen),
	       UN "forms: a Get of the class of its own's held attribute — the whole answer byte-equal to its twin's without it");
	/* part M31 (1b): THE OWNER'S READ-OUT — a held attribute is the module's in every form (stored and driven): meadg reads
	 * it; the twin's absent one is not valid (-14) */
	expect(rs.ro_ok && ro.ro_ok && rb.ro_ok && !ra.ro_ok,
	       UN "forms: the owner's read-out reads the held attribute in every form (restatement, class of its own, bare entry); "
	       "the absent twin's is refused");
	expect(rs.set == OMCI_MR_ATTR_FAILED && ro.set == OMCI_MR_ATTR_FAILED && rb.set == OMCI_MR_ATTR_FAILED &&
	       ra.set == OMCI_MR_ATTR_FAILED, UN "forms: a Set of the held attribute 9, in every form (as the twin's absent one)");
	expect(!rs.sh.uploaded && !ro.sh.uploaded && !rb.sh.uploaded && !rs.sh.defined && !ro.sh.defined && !rb.sh.defined &&
	       rs.sh.set_by_create && ro.sh.set_by_create && rb.sh.set_by_create && !ra.sh.set_by_create,
	       UN "forms: the accessor — the held attribute neither defined nor uploaded, and set by create (the twin's not)");
	/* ITS DEFAULT IS IN THE IMAGE (the forms that state one: a bare entry of a template device takes none) */
	expect(rs.def && !memcmp(rs.defv, hex_01, 1) && ro.def && !memcmp(ro.defv, hex_5a, 2),
	       UN "forms: its default is in the class's image — the restatement's 01, the class of its own's 5a5a");
	if (rs.cr || ro.cr || rb.cr || ra.cr || memcmp(rs.data, c, 20) || ra.data[19] != c[18] || !rs.def || !ro.def) {
		for (u32 k = 0; k < 4; k++) {
			const struct un_run *x = k == 0 ? &rs : k == 1 ? &ro : k == 2 ? &rb : &ra;
			char hx[64];
			for (u32 b = 0; b < 20; b++)
				snprintf(hx + 2 * b, 3, "%02x", x->data[b]);
			SAY("  " UN "forms: %s stored %s\n", k == 0 ? "restatement" : k == 1 ? "own" : k == 2 ? "bare" : "absent twin", hx);
		}
		SAY("  " UN "forms: create %u/%u/%u/%u, layout %#06x/%#06x/%#06x/%#06x, get %u/%u/%u/%u, set %u/%u/%u/%u, def %d %d\n",
		    rs.cr, ro.cr, rb.cr, ra.cr, rs.lay, ro.lay, rb.lay, ra.lay, rs.get[0], ro.get[0], rb.get[0], ra.get[0], rs.set,
		    ro.set, rb.set, ra.set, rs.def, ro.def);
	}
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_request_unsupported_forms);

/* the profile omcid_cfg_resolve gives with gpon.onu.persona = name (every other option unset) */
static const char *g_un_name;
static long un_uci(void *user, const char *path, char *out, u32 cap)
{
	(void)user;
	return str_eq(path, "gpon.onu.persona") && g_un_name ? (long)strlcpy(out, g_un_name, cap) : -1;
}
static int un_envget(void *user, const char *name, char *out, u32 cap)
{
	(void)user; (void)name; (void)out; (void)cap;
	return -16;
}
static bool un_file(void *user, const char *path)
{
	(void)user;
	return !strncmp(path, "/etc/mibs/", 10);
}
static void un_resolve(struct omcid_cfg *cfg, const char *name)
{
	const struct omcid_cfg_io io = { NULL, un_uci, un_envget, un_file, NULL, 0 };
	g_un_name = name;
	omcid_cfg_resolve(cfg, 0, &io);
	g_un_name = NULL;
}

static void t_request_unsupported_key(void)
{
	static struct omcid_cfg a, b, a2;
	const struct omcid_library *l = un_load();
	bool ok;
	if (!un_in(l, "un2") || !un_in(l, "ab2k")) {
		expect(0, UN "key: the synthetic library loads");
		omcid_test_lib_sweep();
		return;
	}
	un_resolve(&a, "un2");
	un_resolve(&a2, "un2b");
	un_resolve(&b, "ab2k");
	ok = a.prof.base && b.prof.base && a2.prof.base && a.prof.key[0] && b.prof.key[0];
	expect(ok && str_eq(a.prof.key, a2.prof.key) && str_eq(a.prof.model_key, a2.prof.model_key),
	       UN "key: the control — two twins that differ only in their names have the same keys");
	expect(ok && !str_eq(a.prof.key, b.prof.key) && !str_eq(a.prof.model_key, b.prof.model_key),
	       UN "key: unsupported [7] against absent [7] (the class facts differ in that list alone) — the keys differ");
	if (!ok)
		SAY("  " UN "key: bases %p %p %p\n", (const void *)a.prof.base, (const void *)a2.prof.base, (const void *)b.prof.base);
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_request_unsupported_key);

static void t_request_unsupported_export(void)
{
	static struct omcid_cfg cfg;
	static char exp[65536], wrap[65536 + 64];
	static const char *const WANT[] = { "un1", "un2" };
	const struct omcid_library *l = un_load();
	for (u32 i = 0; i < ARRAY_LEN(WANT); i++) {
		struct omcid_lib_local res;
		char why[200] = "", name[160];
		strbuf sb;
		bool ok, lists, taken;
		if (!un_in(l, WANT[i])) {
			expect(0, UN "export: the synthetic library loads");
			break;
		}
		un_resolve(&cfg, WANT[i]);
		sb_init(&sb, exp, sizeof exp);
		ok = omcid_profile_export(&cfg, &sb, why, sizeof why) == 0 && !sb.overflow;
		lists = i == 0 ? strstr(exp, "{\"n\":7,\"size\":1,\"access\":\"RWS\"}") && strstr(exp, "\"unsupported\":[7]") &&
				 strstr(exp, "\"unsupported\":[2]")
			       : strstr(exp, "\"unsupported\":[7]") && !strstr(exp, "\"absent\":[7]");
		snprintf(wrap, sizeof wrap, "{\"format\": 4, \"kind\": \"export\", %s", exp + 1);
		memset(&res, 0, sizeof res);
		taken = ok && omcid_library_check_profile(omcid_library_current(), NULL, wrap, (u32)strlen(wrap), &res);
		snprintf(name, sizeof name, UN "export: %s — the list written in %s, and THE loader takes the export again", WANT[i],
			 i == 0 ? "both forms (the restatement's item keeps its word; the class of its own's)" :
				  "the bare entry (no `absent` beside it)");
		expect(ok && lists && taken, name);
		if (!ok || !lists || !taken)
			SAY("  " UN "export %s: %s %s\n  %.900s\n", WANT[i], why, res.error, exp);
	}
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_request_unsupported_export);

/* part M31 (1b): THE MESSAGES A CLASS TAKES are counted over what the OLT is SHOWN — a held attribute never makes a class of its
 * own take a Set (its only writable attribute held: 65022) or a Get next (its only table held: 65023); against twins without it */
static void t_request_unsupported_messages(void)
{
	const struct omcid_library *l = un_load();
	const struct omcid_persona *un3 = un_in(l, "un3"), *ab3 = un_in(l, "ab3");
	u8 r[2][4], one = 1, c2[2] = { 1, 2 }, gn[4] = { 0x40, 0x00, 0x00, 0x00 };
	bool set_reg[2] = { false, false }, gn_reg[2] = { false, false }, env[2] = { false, false };
	for (int k = 0; k < 2; k++) {
		const struct me_class *x, *y;
		memset(r[k], 0xee, sizeof r[k]);
		env[k] = un_env(k ? ab3 : un3);
		if (!env[k])
			continue;
		x = omcid_class_resolve(65022);
		y = omcid_class_resolve(65023);
		set_reg[k] = x && x->actions[OMCI_ACT_SET];
		gn_reg[k] = y && y->actions[OMCI_ACT_GET_NEXT];
		r[k][0] = un_req(OMCI_ACT_CREATE, 65022, 1, 0, c2, k ? 1u : 2u);
		r[k][1] = un_req(OMCI_ACT_SET, 65022, 1, 0x8000, &one, 1);
		r[k][2] = un_req(OMCI_ACT_CREATE, 65023, 1, 0, c2, 1);
		r[k][3] = un_req(OMCI_ACT_GET_NEXT, 65023, 1, 0, gn, sizeof gn);
		un_end();
	}
	expect(env[0] && env[1], UN "messages: both devices' MIBs build");
	expect(env[0] && env[1] && !set_reg[0] && !set_reg[1] && r[0][0] == OMCI_MR_OK && r[0][1] == r[1][1],
	       UN "messages: a class of its own whose only writable attribute is held takes no Set — its Set answered as its twin's "
	       "without the attribute");
	expect(env[0] && env[1] && !gn_reg[0] && !gn_reg[1] && r[0][2] == OMCI_MR_OK && r[0][3] == r[1][3],
	       UN "messages: a class of its own whose only table attribute is held takes no Get next — answered as its twin's");
	if (!env[0] || !env[1] || set_reg[0] || gn_reg[0] || r[0][1] != r[1][1] || r[0][3] != r[1][3])
		SAY("  " UN "messages: set registered %d/%d get-next %d/%d; answers create %u/%u set %u/%u create %u/%u get-next %u/%u\n",
		    set_reg[0], set_reg[1], gn_reg[0], gn_reg[1], r[0][0], r[1][0], r[0][1], r[1][1], r[0][2], r[1][2], r[0][3], r[1][3]);
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_request_unsupported_messages);

/* part M31 (1b): AN OWNER'S `present` / `r` / `rw` ROW OVER A HELD ATTRIBUTE makes it shown — THE FACT after each (present, out of
 * absent AND of unsupported: the subset rule), the bare entry and the restatement; and the export of a custom profile carrying
 * the row writes no `unsupported` of it, the loader taking it again */
struct un_kv { const char *k, *v; };
static const struct un_kv *g_un_kv;
static long un_uci_kv(void *user, const char *path, char *out, u32 cap)
{
	(void)user;
	for (const struct un_kv *q = g_un_kv; q && q->k; q++)
		if (str_eq(q->k, path))
			return (long)strlcpy(out, q->v, cap);
	return -1;
}
static void t_request_unsupported_rows(void)
{
	static const char *const ROWS[] = { "280.7=present", "280.7=r", "280.7=rw" };
	static const char *const DEVS[] = { "un2", "un1" };
	static struct omcid_cfg cfg;
	static char exp[65536], wrap[65536 + 64];
	const struct omcid_library *l = un_load();
	const u16 bit = omci_attr_bit(7);
	for (u32 d = 0; d < ARRAY_LEN(DEVS); d++)
		for (u32 k = 0; k < ARRAY_LEN(ROWS); k++) {
			const struct omcid_persona *p = un_in(l, DEVS[d]);
			const struct omcid_lib_class *lc;
			const struct un_kv uci[] = { { "gpon.onu.persona", "u_m31" }, { "gpon.u_m31", "profile" },
						     { "gpon.u_m31.base", DEVS[d] }, { "gpon.u_m31.attr", ROWS[k] }, { NULL, NULL } };
			const struct omcid_cfg_io io = { NULL, un_uci_kv, un_envget, un_file, NULL, 0 };
			struct omcid_lib_local res;
			char name[200], why[200] = "";
			strbuf sb;
			bool fact, ok, taken;
			if (!p) {
				expect(0, UN "rows: the synthetic library loads");
				omcid_test_lib_sweep();
				return;
			}
			omcid_test_persona_set(p);
			omcid_test_rows_set(OMNG_PROW_ATTR, ROWS[k]);
			lc = omcid_persona_class_fact(280);
			fact = lc && (lc->present & bit) && !(lc->absent & bit) && !(lc->unsupported & bit);
			snprintf(name, sizeof name, UN "rows: %s over the %s's held attribute — the fact present, out of absent and of "
				 "unsupported", ROWS[k], d ? "restatement" : "bare entry");
			expect(fact, name);
			if (!fact)
				SAY("  " UN "rows %s %s: present %#06x absent %#06x unsupported %#06x\n", DEVS[d], ROWS[k], lc ? lc->present : 0,
				    lc ? lc->absent : 0, lc ? lc->unsupported : 0);
			omcid_test_rows_set(OMNG_PROW_ATTR, NULL);
			omcid_test_persona_set(NULL);
			g_un_kv = uci;
			omcid_cfg_resolve(&cfg, 0, &io);
			g_un_kv = NULL;
			sb_init(&sb, exp, sizeof exp);
			ok = omcid_profile_export(&cfg, &sb, why, sizeof why) == 0 && !sb.overflow;
			snprintf(wrap, sizeof wrap, "{\"format\": 4, \"kind\": \"export\", %s", exp + 1);
			memset(&res, 0, sizeof res);
			taken = ok && omcid_library_check_profile(omcid_library_current(), NULL, wrap, (u32)strlen(wrap), &res);
			snprintf(name, sizeof name, UN "rows: %s over the %s's held attribute — the export writes no `unsupported` of it "
				 "and THE loader takes it again", ROWS[k], d ? "restatement" : "bare entry");
			expect(ok && taken && !strstr(exp, "\"unsupported\":[7]"), name);
			if (!ok || !taken || strstr(exp, "\"unsupported\":[7]"))
				SAY("  " UN "rows export %s %s: %s %s\n  %.900s\n", DEVS[d], ROWS[k], why, res.error, exp);
		}
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_request_unsupported_rows);

/* W1334 part O6i (W1434 §5.2): AN OWNER'S `=absent` ROW HIDES AN ATTRIBUTE, IT NEVER UNMAKES IT — the row lays the held state
 * (omcid_library_attr_unsupported) on every form: over ME 280's egress marking (7, set by create) of a restatement with a
 * NON-ZERO default (ow1), of a bare entry (ow2) and of a class no layer states (ab3: none) — against each device BY NAME (no row):
 * the row applied; the OLT's Create of the whole content stored as by name and the DRIVER'S REQUESTS the same; its default in
 * the class's image as by name; a Get of 7 answered as the absent twin's (ab2) with no byte of it; a Set 9; the accessor leaves
 * it out of the upload and of the defined set, set by create kept. Over an attribute the model already holds (un1's 7) the row
 * is `same`; a second row over the same attribute is refused (one row an attribute) */
static struct cap g_un_cap;
static u32 un_digest(u32 from, char *o, u32 cap_)
{
	u32 k = 0, n = 0;
	o[0] = 0;
	for (u32 i = from; i < g_un_cap.n && k + 40 < cap_; i++, n++) {
		u32 h = 2166136261u;
		u32 sz = g_un_cap.ev[i].size < sizeof g_un_cap.ev[i].buf ? g_un_cap.ev[i].size : (u32)sizeof g_un_cap.ev[i].buf;
		for (u32 j = 0; j < sz; j++)
			h = (h ^ g_un_cap.ev[i].buf[j]) * 16777619u;
		k += (u32)snprintf(o + k, cap_ - k, "%s%x/%u/%08x", k ? "," : "", g_un_cap.ev[i].cmd, g_un_cap.ev[i].size, h);
	}
	return n;
}
struct un_own {
	bool env, made;
	u8 st, why, cr, set, data[24], gall[OMCI_BASELINE_CONTENT];
	u32 glen, nreq;
	struct omcid_attr_shown sh;
	u16 lay, def_mask, unsup;
	u8 defv;
	char req[3000];
};
static void un_owner(const struct omcid_persona *d, const char *row, const u8 *c, u32 nc, struct un_own *o)
{
	const struct omcid_profile *p;
	const struct omcid_lib_class *lc;
	const struct me *m;
	u8 v = 0x77;
	u32 e0;
	memset(o, 0, sizeof *o);
	o->cr = o->set = o->st = 0xee;
	omcid_test_rows_set(OMNG_PROW_ATTR, row);
	o->env = un_env(d);
	if (!o->env) {
		omcid_test_rows_set(OMNG_PROW_ATTR, NULL);
		return;
	}
	p = omcid_profile_get();
	o->st = row && p ? p->rows[OMNG_PROW_ATTR].state[0] : OMCID_CS_APPLIED;
	o->why = row && p ? p->rows[OMNG_PROW_ATTR].why[0] : OMCID_RW_NONE;
	memset(&g_un_cap, 0, sizeof g_un_cap);
	g_un_cap.fake = true;
	omcid_test_cli_ctx()->dev_issue = cap_issue;
	omcid_test_cli_ctx()->dev_user = &g_un_cap;
	e0 = g_un_cap.n;
	o->cr = un_req(OMCI_ACT_CREATE, 280, 1, 0, c, nc);
	o->nreq = un_digest(e0, o->req, sizeof o->req);
	if ((m = mib_me_find(omcid_test_cli_mib(), 280, 1)) != NULL) {
		o->made = true;
		memcpy(o->data, m->data, sizeof o->data);
		o->lay = dp_sbc_layout(m->cls);
		omcid_attr_shown(omcid_test_cli_mib(), m->cls, 7, &o->sh);
	}
	(void)un_req(OMCI_ACT_GET, 280, 1, omci_attr_bit(7), NULL, 0);
	o->glen = g_un_r.content_len <= sizeof o->gall ? g_un_r.content_len : 0u;
	memcpy(o->gall, g_un_r.content, o->glen);
	o->set = un_req(OMCI_ACT_SET, 280, 1, omci_attr_bit(7), &v, 1);
	if ((lc = omcid_persona_class_fact(280)) != NULL) {
		o->def_mask = lc->def_mask;
		o->unsup = lc->unsupported;
		if (lc->def && lc->def_on && (lc->def_mask & omci_attr_bit(7))) {
			const struct me_attr *a = un_attr(lc->def_on, 7);
			o->defv = a ? lc->def[a->offset] : 0;
		}
	}
	un_end();
	omcid_test_rows_set(OMNG_PROW_ATTR, NULL);
}
static void t_request_unsupported_owner_absent(void)
{
	static const char *const DEV[] = { "ow1", "ow2", "ab3" };
	static const char *const FORM[] = { "a restatement (a non-zero default)", "a bare entry", "a class no layer states" };
	const struct omcid_library *l = un_load();
	const struct omcid_persona *ab2 = un_in(l, "ab2"), *un1 = un_in(l, "un1");
	u8 c[20];
	struct un_own tw, a, n;
	char name[300];
	set_be32(c, 1000000); set_be32(c + 4, 2000000); set_be32(c + 8, 3000); set_be32(c + 12, 4000);
	c[16] = 0; c[17] = 2; c[18] = 2; c[19] = 1;
	if (!ab2 || !un1 || !un_in(l, DEV[0]) || !un_in(l, DEV[1]) || !un_in(l, DEV[2])) {
		expect(0, UN "owner absent: the synthetic library loads");
		omcid_test_lib_sweep();
		return;
	}
	un_owner(ab2, NULL, c, sizeof c, &tw);   /* (the absent twin: the record lacks 7 — its Get's answer) */
	for (u32 f = 0; f < ARRAY_LEN(DEV); f++) {
		const struct omcid_persona *d = un_in(l, DEV[f]);
		bool ok;
		un_owner(d, NULL, c, sizeof c, &n);
		un_owner(d, "280.7=absent", c, sizeof c, &a);
		snprintf(name, sizeof name, UN "owner absent: %s — 280.7=absent applied, the attribute held (absent for the OLT, "
			 "its default and its place kept)", FORM[f]);
		expect(a.env && n.env && a.st == OMCID_CS_APPLIED && (a.unsup & 0x0200) && a.def_mask == n.def_mask &&
		       a.defv == n.defv && (f || a.defv == 0x01), name);
		snprintf(name, sizeof name, UN "owner absent: %s — the OLT's Create carried as by name: the content stored as sent, "
			 "the Create's layout and THE DRIVER'S REQUESTS the model's by name", FORM[f]);
		ok = a.cr == OMCI_MR_OK && n.cr == OMCI_MR_OK && a.made && n.made && !memcmp(a.data, n.data, sizeof a.data) &&
		     !memcmp(a.data, c, 20) && a.lay == n.lay && (a.lay & 0x0200) && a.nreq == n.nreq && str_eq(a.req, n.req);
		expect(ok, name);
		if (!ok)
			SAY("  " UN "owner absent %s: create %u/%u layout %#06x/%#06x requests %u/%u\n    %s\n    %s\n", DEV[f], a.cr,
			    n.cr, a.lay, n.lay, (unsigned)a.nreq, (unsigned)n.nreq, a.req, n.req);
		snprintf(name, sizeof name, UN "owner absent: %s — a Get of it answered as the absent twin's (no byte of it), a Set "
			 "9, out of the upload and the defined set, set by create kept", FORM[f]);
		expect(a.glen && a.glen == tw.glen && !memcmp(a.gall, tw.gall, a.glen) && a.set == OMCI_MR_ATTR_FAILED &&
		       !a.sh.defined && !a.sh.uploaded && a.sh.set_by_create && n.sh.defined && n.sh.uploaded, name);
	}
	/* over an attribute the model already holds: `same`; a second row over the same attribute: refused — after an applied row,
	 * and (part O6j: one row an attribute, whatever its verdict) after a `same` one */
	un_owner(un1, "280.7=absent", c, sizeof c, &a);
	expect(a.env && a.st == OMCID_CS_SAME && a.why == OMCID_RW_ALREADY && (a.unsup & 0x0200),
	       UN "owner absent: over an attribute the model holds unsupported — same (it is so already), held as before");
	{
		static const char *const TWO[] = { "280.7=absent 280.7=r", "280.7=absent 280.7=rw", "280.7=absent 280.7=present" };
		for (u32 k = 0; k < ARRAY_LEN(TWO); k++) {
			const struct omcid_profile *p;
			const struct omcid_lib_class *lc;
			omcid_test_rows_set(OMNG_PROW_ATTR, TWO[k]);
			omcid_test_persona_set(un1);
			p = omcid_profile_get();
			lc = omcid_persona_class_fact(280);
			snprintf(name, sizeof name, UN "owner absent: %s over the model's held attribute — row 1 same, row 2 refused (an "
				 "earlier row already names it), the attribute still held", TWO[k]);
			expect(p && p->rows[OMNG_PROW_ATTR].state[0] == OMCID_CS_SAME &&
			       p->rows[OMNG_PROW_ATTR].state[1] == OMCID_CS_REFUSED && p->rows[OMNG_PROW_ATTR].why[1] == OMCID_RW_TWICE &&
			       lc && (lc->unsupported & 0x0200), name);
			omcid_test_persona_set(NULL);
			omcid_test_rows_set(OMNG_PROW_ATTR, NULL);
		}
	}
	{
		const struct omcid_profile *p;
		omcid_test_rows_set(OMNG_PROW_ATTR, "280.7=absent 280.7=r");
		omcid_test_persona_set(un_in(l, "ow1"));
		p = omcid_profile_get();
		expect(p && p->rows[OMNG_PROW_ATTR].state[0] == OMCID_CS_APPLIED && p->rows[OMNG_PROW_ATTR].state[1] == OMCID_CS_REFUSED &&
		       p->rows[OMNG_PROW_ATTR].why[1] == OMCID_RW_TWICE,
		       UN "owner absent: a second row over the same attribute is refused (an earlier row already names it)");
		omcid_test_persona_set(NULL);
		omcid_test_rows_set(OMNG_PROW_ATTR, NULL);
	}
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_request_unsupported_owner_absent);

/* W1334 part O6i (the layout seam, O6e (2)'s STOP): AN OWNER'S ROW IS JUDGED AND LAID ON THE LAYOUT THE MODULE REGISTERS UNDER
 * THE RUN IN FORCE — ME 336 has two (its second at OMCC 0xA4 / 0xB4); over a base no layer of which states the class (un1): with
 * the owner's omcc_version 164 the row over attribute 10 (of the second layout alone) is applied, laid on layout 2, and the
 * export names that layout (so the copy registers it); at the module's own 160 the same row is refused (that class has no such
 * attribute); the command line's -o 164 (the run the caller hands the resolve) as the owner's option; a row over attribute 2 (of
 * both layouts) at 164 exported on layout 2 */
static void un_resolve_kv(struct omcid_cfg *cfg, const struct un_kv *kv, u32 given, u32 argv_omcc)
{
	struct omcid_cfg_io io = { NULL, un_uci_kv, un_envget, un_file, NULL, 0 };
	io.omcc_argv = argv_omcc;
	g_un_kv = kv;
	omcid_cfg_resolve(cfg, given, &io);
	g_un_kv = NULL;
}
static void t_request_unsupported_owner_layout(void)
{
	static struct omcid_cfg cfg;
	static char exp[65536], wrap[65536 + 64];
	const struct omcid_library *l = un_load();
	static const char *const ROW[] = { "336.10=absent", "336.10=absent", "336.10=absent", "336.2=absent" };
	static const char *const RUN[] = { "164", NULL, NULL, "164" };
	static const u32 ARGV[] = { 0, 0, 164, 0 };
	static const char *const WHAT[] = { "the owner's 164, a row over attribute 10 (the second layout's)",
					    "the module's own 160, the same row", "the command line's -o 164, the same row",
					    "the owner's 164, a row over attribute 2 (both layouts')" };
	if (!un_in(l, "un1")) {
		expect(0, UN "owner layout: the synthetic library loads");
		omcid_test_lib_sweep();
		return;
	}
	for (u32 k = 0; k < ARRAY_LEN(ROW); k++) {
		const struct un_kv kv[] = { { "gpon.onu.persona", "u_s" }, { "gpon.u_s", "profile" }, { "gpon.u_s.base", "un1" },
					   { "gpon.u_s.attr", ROW[k] }, { RUN[k] ? "gpon.onu.omcc_version" : "-", RUN[k] ? RUN[k] : "-" },
					   { NULL, NULL } };
		struct omcid_lib_class tmp;
		struct omcid_lib_local res;
		const struct omcid_lib_class *lc;
		char name[300], why[200] = "";
		bool ok, lay2 = false, taken = false;
		u16 bit = omci_attr_bit(ROW[k][4] == '1' ? 10 : 2);
		strbuf sb;
		un_resolve_kv(&cfg, kv, ARGV[k] ? OMCID_OPT_O : 0, ARGV[k]);
		lc = omcid_prof_class_fact(&cfg.prof, 336, &tmp);
		if (k == 1) {
			ok = cfg.prof.rows[OMNG_PROW_ATTR].state[0] == OMCID_CS_REFUSED &&
			     cfg.prof.rows[OMNG_PROW_ATTR].why[0] == OMCID_RW_NO_ATTR && cfg.prof.nattr == 0;
		} else {
			sb_init(&sb, exp, sizeof exp);
			ok = cfg.prof.rows[OMNG_PROW_ATTR].state[0] == OMCID_CS_APPLIED && lc && omcid_layout_of(336, lc->def_on) == 2u &&
			     (lc->unsupported & bit) && omcid_profile_export(&cfg, &sb, why, sizeof why) == 0 && !sb.overflow;
			lay2 = ok && strstr(exp, "{\"class\":336,\"layout\":2,") != NULL;
			snprintf(wrap, sizeof wrap, "{\"format\": 4, \"kind\": \"export\", %s", exp + 1);
			memset(&res, 0, sizeof res);
			taken = ok && omcid_library_check_profile(omcid_library_current(), NULL, wrap, (u32)strlen(wrap), &res);
			ok = ok && lay2 && taken;
		}
		snprintf(name, sizeof name, UN "owner layout: %s — %s", WHAT[k], k == 1 ? "refused (that class has no such attribute)" :
			 "applied on layout 2, the export names it (layout 2) and THE loader takes it");
		expect(ok, name);
		if (!ok)
			SAY("  " UN "owner layout %u: state %u why %u, layout %u, exported layout 2 %d, taken %d %s %s\n  %.600s\n", k,
			    cfg.prof.rows[OMNG_PROW_ATTR].state[0], cfg.prof.rows[OMNG_PROW_ATTR].why[0],
			    lc ? omcid_layout_of(336, lc->def_on) : 0, lay2, taken, why, res.error, exp);
	}
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_request_unsupported_owner_layout);

/* W1334 part O6j: AN AVC NAMES ONLY AN ATTRIBUTE THE OLT IS SHOWN (omcid_alarm.c omcid_avc_send: omcid_attr_shown `defined`) — the
 * PPTP UNI 0x0101's operational state (11.6, AVC-flagged) changed by the module's internal write (omcid_attr_write: a link's
 * initialisation): under an owner's `11.6=absent` (ow1, against it by name), the model's held 11.6 (av1) and the record's lack
 * (av2) — the write stands, no frame goes out; the ARC (11.12, shown) written after it — one AVC, its bytes those of the device by
 * name; and with no hidden attribute the two writes' frames are those by name (each AVC names one attribute: a write over a
 * shown and a hidden one announces the shown one alone) */
struct un_avc {
	bool env;
	u8 data6[OMCID_ME_DATA_MAX], data12[OMCID_ME_DATA_MAX];   /* the ME's stored bytes after each write */
	u32 n6, n12, len12;
	u8 f12[64];
};
static void un_avc_run(const struct omcid_persona *d, const char *row, struct un_avc *o)
{
	struct me *m;
	u8 op, arc = 1;
	const u8 *f;
	memset(o, 0, sizeof *o);
	omcid_test_rows_set(OMNG_PROW_ATTR, row);
	o->env = un_env(d);
	if (!o->env) {
		omcid_test_rows_set(OMNG_PROW_ATTR, NULL);
		return;
	}
	if ((m = mib_me_find(omcid_test_cli_mib(), 11, 0x0101)) != NULL) {
		const struct me_attr *a6 = un_attr(m->cls, 6);
		op = a6 ? (u8)(m->data[a6->offset] ^ 1u) : 1u;
		omcid_test_cli_tx_reset();
		(void)omcid_attr_write(omcid_test_cli_ctx(), m, 6, &op, 1, 0);
		o->n6 = omcid_test_cli_tx_n();
		memcpy(o->data6, m->data, sizeof o->data6);
		omcid_test_cli_tx_reset();
		(void)omcid_attr_write(omcid_test_cli_ctx(), m, 12, &arc, 1, 0);
		o->n12 = omcid_test_cli_tx_n();
		memcpy(o->data12, m->data, sizeof o->data12);
		if ((f = omcid_test_cli_tx(0, &o->len12)) != NULL && o->len12 <= sizeof o->f12)
			memcpy(o->f12, f, o->len12);
	}
	un_end();
	omcid_test_rows_set(OMNG_PROW_ATTR, NULL);
}
static void t_request_unsupported_avc(void)
{
	const struct omcid_library *l = un_load();
	const struct omcid_persona *ow1 = un_in(l, "ow1"), *av1 = un_in(l, "av1"), *av2 = un_in(l, "av2");
	struct un_avc n, a;
	char name[300];
	if (!ow1 || !av1 || !av2) {
		expect(0, UN "avc: the synthetic library loads");
		omcid_test_lib_sweep();
		return;
	}
	un_avc_run(ow1, NULL, &n);
	expect(n.env && n.n6 == 1 && n.n12 == 1 && n.len12 >= 12 && n.f12[2] == OMCID_MT_AVC &&
	       get_be16(n.f12 + 4) == 11 && get_be16(n.f12 + 8) == omci_attr_bit(12),
	       UN "avc: by name the internal writes of 11.6 and 11.12 each send one AVC naming its attribute (the control)");
	{
		static const char *const WHO[] = { "an owner's 11.6=absent", "the model holding 11.6 unsupported",
						   "the model's record lacking 11.6" };
		const struct omcid_persona *const D[] = { ow1, av1, av2 };
		for (u32 k = 0; k < ARRAY_LEN(D); k++) {
			un_avc_run(D[k], k ? NULL : "11.6=absent", &a);
			snprintf(name, sizeof name, UN "avc: under %s the internal write of 11.6 stores what it stores by name and sends "
				 "no AVC; 11.12's AVC after it goes out alone, its bytes those by name", WHO[k]);
			expect(a.env && a.n6 == 0 && !memcmp(a.data6, n.data6, sizeof a.data6) && a.n12 == 1 &&
			       !memcmp(a.data12, n.data12, sizeof a.data12) && a.len12 == n.len12 && !memcmp(a.f12, n.f12, n.len12), name);
		}
	}
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_request_unsupported_avc);

/* W1334 part O6j: THE RUN IS DECIDED IN ONE PLACE (omcid_config.c omcid_cfg_omcc_run, kept in p->omcc_run) — and it is the version
 * the daemon's own options give (omcid_omcc_version_of over -o as main parses it: the configuration's words in front of the real
 * command line, or the command line alone for a -p start), and what the cells view shows (the persona document's `presented`
 * omcc row, rendered with those options: the value, and no `runs` where it is the version run), on a table of inputs: an owner's
 * valid, refused and absent option; the command line's -o valid, 0, below 128, past 255, unknown; a -p start with and without
 * -o; a reload's second resolve while the first's version is in force */
static char g_un_doc[1u << 20];
static void un_run_view(const struct omcid_cfg *cfg, const struct omcid_opts *o, char *val, char *runs)
{
	struct omcid_rbjson j;
	strbuf sb;
	struct jv d, x, e, y;
	char id[16];
	strcpy(val, "?");
	strcpy(runs, "?");
	sb_init(&sb, g_un_doc, sizeof g_un_doc);
	sb_putc(&sb, '{');
	omcid_profile_render(omcid_rbjson_init(&j, &sb, false), cfg, o);
	sb_putc(&sb, '}');
	d = jv_at(g_un_doc, g_un_doc + sb.len);
	if (!sb_ok(&sb) || !jv_get(d, "persona.cells", &x))   /* (W1334 part O9c: the row omcc of cells[], presented[] left) */
		return;
	for (u32 i = 0;; i++) {
		char path[12];
		snprintf(path, sizeof path, "%u", (unsigned)i);
		if (!jv_get(x, path, &e))
			return;
		if (!jv_get(e, "id", &y) || !jv_str(y, id, sizeof id) || !str_eq(id, "omcc"))
			continue;
		strcpy(val, "null");
		strcpy(runs, "null");
		if (jv_get(e, "in_force.value", &y) && !jv_is_null(y))
			(void)jv_str(y, val, 16);
		if (jv_get(e, "runs", &y) && !jv_is_null(y))
			(void)jv_str(y, runs, 16);
		return;
	}
}
static void t_request_unsupported_run(void)
{
	static const struct { const char *argv[5], *uci; int in_force; u8 run; } R[] = {
		{ { NULL }, NULL, 160, 160 }, { { NULL }, "164", 160, 164 }, { { NULL }, "abc", 160, 160 },
		{ { NULL }, "420", 160, 160 }, { { NULL }, NULL, 164, 160 },
		{ { "-o", "164", NULL }, "180", 160, 164 }, { { "-o", "0", NULL }, "180", 160, 0x82 },
		{ { "-o", "100", NULL }, NULL, 160, 0x82 }, { { "-o", "420", NULL }, NULL, 160, 0x82 },
		{ { "-o", "165", NULL }, NULL, 160, 0x82 },
		{ { "-p", "/etc/mibs/data_1g_8q_us1280_ds512.ini", "-o", "164", NULL }, NULL, 160, 164 },
		{ { "-p", "/etc/mibs/data_1g_8q_us1280_ds512.ini", NULL }, NULL, 160, 0x82 },
		{ { "-p", "/etc/mibs/data_1g_8q_us1280_ds512.ini", "-o", "420", NULL }, NULL, 160, 0x82 },
	};
	static struct omcid_cfg cfg;
	char name[300];
	for (u32 k = 0; k < ARRAY_LEN(R); k++) {
		const struct un_kv kv[] = { { R[k].uci ? "gpon.onu.omcc_version" : "-", R[k].uci ? R[k].uci : "-" }, { NULL, NULL } };
		struct omcid_cfg_io io = { NULL, un_uci_kv, un_envget, un_file, NULL, 0 };
		struct omcid_opts o;
		char *av[16], *cv[OMCID_CFG_ARGV_MAX + 16], val[16], runs[16], want[8];
		int n = 0, cn = 0;
		bool ok;
		av[n++] = (char *)"omcid";
		for (u32 w = 0; R[k].argv[w]; w++)
			av[n++] = (char *)R[k].argv[w];
		omcid_omcc_version_set((u8)R[k].in_force);   /* (the version in force when the configuration is resolved) */
		ok = omcid_opts_parse(&o, n, av, NULL) == 0;
		io.omcc_argv = o.omcc;
		g_un_kv = kv;
		omcid_cfg_resolve(&cfg, o.given, &io);
		g_un_kv = NULL;
		if (ok && cfg.from_uci) {   /* (main's opts_from: the configuration's words in front of the real ones) */
			cv[cn++] = (char *)"omcid";
			for (int i = 0; i < cfg.argc; i++)
				cv[cn++] = (char *)cfg.argv[i];
			for (int i = 1; i < n; i++)
				cv[cn++] = av[i];
			ok = omcid_opts_parse(&o, cn, cv, NULL) == 0;
		}
		un_run_view(&cfg, &o, val, runs);
		{
			char words[96] = "";
			u32 wl = 0;
			for (u32 w = 0; R[k].argv[w] && wl < sizeof words; w++)
				wl += (u32)snprintf(words + wl, sizeof words - wl, "%s%s", w ? " " : "", R[k].argv[w]);
			snprintf(want, sizeof want, "%u", (unsigned)R[k].run);
			snprintf(name, sizeof name, UN "run: argv [%s], uci %s, %u in force — the run %u, the daemon's options give it, "
				 "the view shows it (no runs)", words, R[k].uci ? R[k].uci : "none", (unsigned)R[k].in_force,
				 (unsigned)R[k].run);
		}
		expect(ok && cfg.prof.omcc_run == R[k].run && omcid_omcc_version_of(o.omcc) == R[k].run && str_eq(val, want) &&
		       str_eq(runs, "null"), name);
		if (!(ok && cfg.prof.omcc_run == R[k].run && str_eq(val, want) && str_eq(runs, "null")))
			SAY("  " UN "run %u: resolve %u daemon %u view value %s runs %s\n", (unsigned)k, (unsigned)cfg.prof.omcc_run,
			    (unsigned)omcid_omcc_version_of(o.omcc), val, runs);
	}
	omcid_omcc_version_set(OMCID_OMCC_DEFAULT);
}
OMCID_UTEST(t_request_unsupported_run);

/* W1334 part O10b: TO THE OLT A CLASS IT HOLDS NO COPY OF DOES NOT EXIST (omcid_alarm.c me_quiet, omcid_alarm_set, the Get all
 * alarms snapshot — the one predicate omcid_persona_class_denied). The G-010G-R template (e0) and the same template under a model
 * whose class set leaves 11 and 6 out with its policy's word 4 (eb, made from the template's own classes). For the PPTP UNI 11
 * (AVC 11.6, an alarm) and the circuit pack 6 (AVC 6.7, an alarm), each state: (i) the internal write of the AVC attribute, (ii)
 * an alarm raised and cleared, (iii) Get all alarms and the alarm sequence number, (iv) the upload — and SHOWN AGAIN (the rows
 * dropped, the profile set again, the MIB the same): what the module kept. Hidden: (a) the owner's `C=absent` + unknown_class=4,
 * (a0) the same under unknown_class=0, (b) the model's set; shown: no row, and the owner's row with no word */
static char g_hc_lib[1u << 16];
static bool hc_lib(const char *known)
{
	const struct omcid_library *l;
	snprintf(g_hc_lib, sizeof g_hc_lib,
		 "{\"format\": 4, \"devices\": [{\"name\": \"e0\", \"label\": \"E0\", \"evidence\": \"model\", \"mib\": \"g010g_r.ini\"}%s%s%s], "
		 "\"families\": [{\"name\": \"m31\", \"label\": \"M31\", \"maker\": \"M\", \"software\": \"st\", \"maker_codes\": [\"MTHI\"]}]}",
		 known ? ", {\"name\": \"eb\", \"label\": \"EB\", \"evidence\": \"model\", \"mib\": \"g010g_r.ini\", \"policy\": "
			 "{\"unknown_class\": \"4\"}, \"known_classes\": {\"v\": [" : "", known ? known : "", known ? "]}}" : "");
	omcid_test_lib_sweep();
	l = omcid_test_lib_load(g_hc_lib, NULL, NULL, NULL);
	return l && l->loaded;
}
static bool hc_up(u16 cls, u16 inst)
{
	struct mib *m = omcid_test_cli_mib();
	(void)mib_copy_ex(omcid_test_cli_ctx(), m);
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		if (e && e->class_id == cls && e->instance == inst)
			return true;
	}
	return false;
}
static bool hc_gaa(u16 cls, u16 inst)
{
	u8 rec[OMCID_ALARM_REC_SIZE];
	u16 n = omcid_alarm_snapshot(omcid_test_cli_ctx(), omcid_test_cli_mib(), 0);
	for (u16 i = 0; i < n; i++)
		if (omcid_alarm_snapshot_read(omcid_test_cli_ctx(), i, 1, rec, sizeof rec) == 1 && get_be16(rec) == cls &&
		    get_be16(rec + 2) == inst)
			return true;
	return false;
}
struct hc_out { bool env, up, gaa, up2, gaa2; u32 avc, raise, clear, seq, clear2; u8 stored, stored2; };
static void hc_state(const struct omcid_persona *d, const struct omcid_persona *shown, const char *crow, const char *prow, u16 cls,
		     u8 an, struct hc_out *o)
{
	struct me *m;
	const struct me_attr *at;
	u8 v, s0;
	memset(o, 0, sizeof *o);
	omcid_test_rows_set(OMNG_PROW_CLASS, crow);
	omcid_test_rows_set(OMNG_PROW_POLICY, prow);
	if (!(o->env = un_env(d)) || !(m = mib_me_next(omcid_test_cli_mib(), cls, NULL)) || !(at = un_attr(m->cls, an)) ||
	    at->size != 1) {
		if (o->env)
			un_end();
		o->env = false;
		goto out;
	}
	o->up = hc_up(cls, m->instance);
	v = (u8)(m->data[at->offset] ^ 1u);
	omcid_test_cli_tx_reset();
	(void)omcid_attr_write(omcid_test_cli_ctx(), m, an, &v, 1, 0);
	o->avc = omcid_test_cli_tx_n();
	o->stored = m->data[at->offset];
	s0 = omcid_alarm_seq_get();
	omcid_test_cli_tx_reset();
	(void)omcid_alarm_set(omcid_test_cli_ctx(), m, 0, true);
	o->raise = omcid_test_cli_tx_n();
	o->seq = (u8)(omcid_alarm_seq_get() - s0);
	o->gaa = hc_gaa(cls, m->instance);
	/* the clear while hidden, then raised again: the bookkeeping the class shown again finds */
	omcid_test_cli_tx_reset();
	(void)omcid_alarm_set(omcid_test_cli_ctx(), m, 0, false);
	o->clear = omcid_test_cli_tx_n();
	(void)omcid_alarm_set(omcid_test_cli_ctx(), m, 0, true);
	/* SHOWN AGAIN: the rows dropped / the model shown, the profile set again (the reload's omcid_profile_set), the MIB the same */
	omcid_test_rows_set(OMNG_PROW_CLASS, NULL);
	omcid_test_rows_set(OMNG_PROW_POLICY, NULL);
	omcid_test_persona_set(shown);
	o->up2 = hc_up(cls, m->instance);
	o->stored2 = m->data[at->offset];
	o->gaa2 = hc_gaa(cls, m->instance);
	omcid_test_cli_tx_reset();
	(void)omcid_alarm_set(omcid_test_cli_ctx(), m, 0, false);
	o->clear2 = omcid_test_cli_tx_n();
	un_end();
out:
	omcid_test_rows_set(OMNG_PROW_CLASS, NULL);
	omcid_test_rows_set(OMNG_PROW_POLICY, NULL);
}
static void t_request_unsupported_hidden_class(void)
{
	static const u16 CLS[2] = { 11, 6 };
	static const u8 AN[2] = { 6, 7 };
	static char known[4096];
	const struct omcid_library *l;
	char name[400];
	if (!hc_lib(NULL) || !un_env(un_in(omcid_library_current(), "e0"))) {
		expect(0, UN "hidden class: the template builds");
		return;
	}
	known[0] = 0;
	for (u32 i = 0; i < omcid_test_cli_mib()->nclass; i++) {
		u16 c = omcid_test_cli_mib()->classes[i].class_id;
		if (c != CLS[0] && c != CLS[1])
			snprintf(known + strlen(known), sizeof known - strlen(known), "%s%u", known[0] ? ", " : "", (unsigned)c);
	}
	un_end();
	if (!hc_lib(known)) {
		expect(0, UN "hidden class: the class-set model loads");
		return;
	}
	l = omcid_library_current();
	for (u32 k = 0; k < 2u; k++) {
		static const char *const WHAT[] = { "shown (no row)", "the owner's class row with no word (shown)",
						    "(a) the owner's class row + unknown_class=4", "(a) the owner's class row + unknown_class=0",
						    "(b) a model's class set leaving it out, its word 4" };
		const struct omcid_persona *e0 = un_in(l, "e0"), *eb = un_in(l, "eb");
		struct hc_out o[5];
		char crow[16];
		snprintf(crow, sizeof crow, "%u=absent", (unsigned)CLS[k]);
		hc_state(e0, e0, NULL, NULL, CLS[k], AN[k], &o[0]);
		hc_state(e0, e0, crow, NULL, CLS[k], AN[k], &o[1]);
		hc_state(e0, e0, crow, "unknown_class=4", CLS[k], AN[k], &o[2]);
		hc_state(e0, e0, crow, "unknown_class=0", CLS[k], AN[k], &o[3]);
		hc_state(eb, e0, NULL, NULL, CLS[k], AN[k], &o[4]);
		for (u32 s = 0; s < 5u; s++) {
			bool hidden = s >= 2u, ok;
			if (hidden)
				ok = o[s].env && !o[s].up && o[s].avc == 0 && o[s].raise == 0 && o[s].seq == 0 && !o[s].gaa && o[s].clear == 0;
			else
				ok = o[s].env && o[s].up && o[s].avc == 1 && o[s].raise == 1 && o[s].seq == 1 && o[s].gaa && o[s].clear == 1;
			ok = ok && o[s].stored == o[0].stored && o[s].up2 && o[s].gaa2 && o[s].stored2 == o[0].stored && o[s].clear2 == 1;
			snprintf(name, sizeof name, UN "hidden class: %u under %s — %s; shown again: uploaded, the alarm raised meanwhile "
				 "listed by Get all alarms, the value the module stored, its clear sent (got: env %d up %d AVC %u raise %u "
				 "seq %u GAA %d clear %u | again up %d GAA %d clear %u, stored %u / %u of %u)", (unsigned)CLS[k], WHAT[s],
				 hidden ? "the internal write stores and sends no AVC, the alarm is raised and cleared with no frame and "
				 "no sequence number, Get all alarms lists nothing of it, nothing uploaded" :
				 "one AVC, one alarm frame each way (a number used), listed by Get all alarms, uploaded",
				 o[s].env, o[s].up, (unsigned)o[s].avc, (unsigned)o[s].raise, (unsigned)o[s].seq, o[s].gaa,
				 (unsigned)o[s].clear, o[s].up2, o[s].gaa2, (unsigned)o[s].clear2, (unsigned)o[s].stored,
				 (unsigned)o[s].stored2, (unsigned)o[0].stored);
			expect(ok, name);
		}
	}
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_request_unsupported_hidden_class);
