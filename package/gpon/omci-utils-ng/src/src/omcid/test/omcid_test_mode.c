/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_mode.c — W1079 (the user, 2026-11-03, final: "if the OLT asks for a ME, we should always assume the OEM ONT has it
 * and we should fake, unless of course we have data (logs, firmware) that tell us the OEM ONT does not have it and replies in
 * some other way"): WHICH ANSWER RULE a session gets, and the rules of the default policy W1079 added (omcid_persona.h "THE
 * RULE", "THE DEFAULT POLICY" 2. / 3., "THE RESOURCE REFUSAL"). Every serial below is synthetic.
 *
 *   t_mode_select     a persona only from model-level evidence: the FGW6 by its identity; Huawei's MA5671A only by gpon.onu.persona — never by an
 *                     `use` (TASKS #707: no serial and no ONU-G string selects it); the serial makers' STACKS (W1091): Huawei's
 *                     facts applied (maker consensus) and its OMCC 0x85 (W1086), FiberHome's one image provisional (listed,
 *                     not applied)
 *   t_mode_config     the serial in use (gpon.onu.nSerial, else the env's nSerial, else gSerial; either notation) -> its maker
 *                     code; identity first; an HWTC serial, cloned or the stick's own factory one -> the Huawei stack and its
 *                     presented OMCC 0x85 (the device's first, the owner's omcc_version over both, a refused one as if empty);
 *                     an answer persona keeps the module's template and layout; omcid.json says the rule, the serial's maker
 *                     code (PTIN) and the family it names — none for PTIN (W1414: three software stacks under that code) —
 *                     never the serial's other characters
 *   t_mode_strict     under the strict ma5671a_own the W1066 corpus refusals answer as before the default policy (Create 292
 *                     4, Create 84 with no ME 47 3, Set of an absent PPTP 5, a refused value 3, the PPTP's Get 5), nothing
 *                     stored or recorded; the same frames with no persona are answered done
 *   t_mode_coherence  the default policy never answers "Set 0 / Get 5": a Set it answered done reads back as set
 *   t_mode_probe      a probe of what nobody created or set is answered as an existing ME would (a modelled class: its layout,
 *                     zeros; any other: success, no attribute; a Test: success), recorded, nothing stored; W1091: the STOCK
 *                     ONT's facts, never the OLT's maker — the G-010G-R (no ME 441: 4; its ALU class 65296 with its own
 *                     default; 336, which it lacks, omcid's own), a cloned Huawei serial (441: 4; 350 a7 = 0 / a14, 373 a14 =
 *                     3 from the maker's MIB; a Create of 350 / a Set of 373: 2, nothing stored), the ZTE F601 (ME 247's Test:
 *                     omcid's own); behind a Nokia / ZTE OLT with no stock-ONT data both are faked; a strict persona fakes nothing
 *   t_mode_resource   a write the module drives and cannot fit (the driver refuses: a Set of ME 84 whose new GPE tagging
 *                     filter has no room) is refused with the class's own code under the default policy and a strict persona,
 *                     answered 0 only under the promiscuous one; the owner's record (`refused[]`, cause "driver") in every
 *                     mode; the next frame starts clean; the memory floor marks the cause "memory"
 */
#include "omcid_test.h"
#include "../common/omng_status.h"   /* OMNG_PERSONA_DOC_MAX: the persona member's buffer */
#include "omcid_config.h"
#include "omcid_persona.h"
#include "omcid_library.h"
#include "omcid_svc.h"
#include "omcid_uni.h"
#include "omcid_equip.h"
#include "omcid_table.h"
#include "omcid_ubusapi.h"
#include "omcid_vlan.h"
#include "omcid_rbjson.h"
#include "omcid_rows.h"
#include "../common/omng_prof_rows.h"
#include "omcid_asked.h"   /* the owner's record of an OEM value refusal */ /*@ W1164 */
#include "omcid_profile.h" /* the resolved profile */ /*@ W1189 */
#include "omcid_qos.h"     /* omcid_traffic_management_opt, the option the module runs */ /*@ W1164 */
#include "omcid_olt.h"     /* the kept OLT, the modes */ /*@ W1344 */
#include "str/str.h"
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------------------------------------ the selection */
static void t_mode_select(void)
{
	const struct omcid_persona *own = omcid_persona_find("ma5671a_own"), *f = omcid_persona_find("fgw6");
	const struct omcid_persona *fh = omcid_persona_family_of("FHTT"), *hw = omcid_persona_family_of("HWTC");
	expect(own && f, "mode: the FGW6 and the MA5671A (its own firmware) personas are in the shipped library");
	if (!own || !f)
		return;
	expect(omcid_persona_match("PTIN", "GR141IG") == omcid_persona_device("fgw6"), "mode select: PTIN / GR141IG -> the FGW6 (its identity)");
	expect(omcid_persona_match("HWTC", "MA5671A-G1") == NULL && omcid_persona_match("SPGA", "SPGMAC") == NULL &&
	       omcid_persona_match(NULL, NULL) == NULL && omcid_persona_match("", "") == NULL,
	       "mode select: the ONU-G strings alone never select the MA5671A (nor does no identity)");
	/* the MA5671A's own firmware is chosen only by gpon.onu.persona — no identity, no
	 * serial selects it */ /*@ TASKS #707 (the user, 2026-11-05) */
	expect(own->unsupported == OMCID_UNSUP_REFUSE && omcid_persona_shape(own) && own->nids == 0 && omcid_test_cnum(own, "257.2") == 160 && omcid_test_cnum(own, "256.4") == 2 &&
	       omcid_test_ctext(own, "256.2") && str_eq(omcid_test_ctext(own, "256.2"), "CC4.A") && own->family_name &&
	       str_eq(own->family_name, "lantiq") && !own->nsink && omcid_test_pol(&own->policy, 0, 0, OMCID_GU_1, 0, 0) && own->next_len == 8 &&
	       own->nclasses == 9 && own->classes[0].cls.class_id == 347 && own->classes[0].absent == 0x0002u,
	       "mode select: ma5671a_own is a strict answer persona no identity matches (by name only), with its own MIB text "
	       "(a shape persona: Huawei's data_1g_8q.ini with the module's queue values, W1364); nine class facts: ME 347 "
	       "without G.988's attribute 15 (TASKS #736) and the eight classes its decode hands in (350, 353, 370, 373, 376, "
	       "65427, 65437, 65456: its firmware's own records), it states stock2's extended answer lengths (W1164) and "
	       "stock2's answer to a Get of an undefined attribute (quirk get_undefined_attr_1, TASKS #686)");
	expect(omcid_persona_family_of("ZTEG") && omcid_persona_family_of("ZTEG")->answers == OMCID_ANS_PROMISC &&
	       hw && hw->answers == OMCID_ANS_STRICT && omcid_persona_family_of("ALCL") == NULL && fh && fh->answers == OMCID_ANS_STRICT &&
	       omcid_persona_family_of("PTIN") == NULL && omcid_persona_family_named("broadcom") &&
	       omcid_persona_family_named("broadcom")->answers == OMCID_ANS_PROMISC &&
	       omcid_persona_family_of("SPGA") == NULL && omcid_persona_family_of("") == NULL && omcid_persona_family_of(NULL) == NULL,
	       "mode select: the serial makers' stacks (W1081-W1083, W1088); another maker or none -> no stack; ALCL none (W1303: two "
	       "software families — CIG's and Nokia's — under that code: a device names its stack); PTIN none (W1414: Broadcom's "
	       "gateways, Lantiq's SFU and a BroadLight ONT under that code) — the broadcom family is a model's own");
	/* what each stack APPLIES — Huawei's facts are maker consensus, FiberHome's rest on one image (provisional: listed,
	 * never applied) */ /*@ W1091 */
	/*@ (W1372, W1334 §5.5: every statement carries its own evidence; the resolver holds a provisional one) */
	expect(hw && hw->nknown > 150 && hw->nrefusals >= 2 && hw->nclasses >= 2 &&
	       hw->fact_ev[OMCID_PF_KNOWN] == OMCID_PEV_MAKER && hw->refusals[0].evidence == OMCID_PEV_MAKER && fh && fh->nknown &&
	       fh->nsuccess && fh->fact_ev[OMCID_PF_KNOWN] == OMCID_PEV_PROVISIONAL &&
	       fh->fact_ev[OMCID_PF_SUCCESS] == OMCID_PEV_PROVISIONAL, "mode select: the Huawei stack states its maker facts; "
	       "FiberHome's one image is provisional (its known / success classes stated provisional: held by the resolver)");
	/* the Huawei stack presents OMCC 0x85; no other stack names one */ /*@ TASKS #707 (W1086: 0x85 in every Huawei ONT build read) */
	expect(hw && omcid_test_cnum(hw, "257.2") == 0x85 && fh && omcid_test_cnum(fh, "257.2") < 0 && omcid_test_cnum(omcid_persona_family_named("broadcom"), "257.2") < 0 &&
	       omcid_test_cnum(omcid_persona_family_of("ZTEG"), "257.2") < 0 && omcid_test_cnum(omcid_persona_family_named("cig"), "257.2") < 0,
	       "mode select: the Huawei stack presents OMCC 0x85 (133), the other stacks none");
}
OMCID_UTEST(t_mode_select);

/* ------------------------------------------------------------------------------------------------ the configuration */
struct mkv { const char *k, *v; };
static const struct mkv *g_uci, *g_env;
static long m_uci(void *user, const char *path, char *out, u32 cap)
{
	(void)user;
	for (const struct mkv *p = g_uci; p && p->k; p++)
		if (str_eq(p->k, path))
			return (long)strlcpy(out, p->v, cap);
	return -1;
}
static int m_env(void *user, const char *name, char *out, u32 cap)
{
	(void)user;
	for (const struct mkv *p = g_env; p && p->k; p++)
		if (str_eq(p->k, name)) {
			strlcpy(out, p->v, cap);   /* the value (omcid_main.c hook_env_get) */
			return 0;
		}
	return -16;
}
static bool m_file(void *user, const char *path)
{
	(void)user;
	return str_eq(path, "/etc/mibs/data_1g_8q_us1280_ds512.ini") || str_eq(path, "/etc/mibs/data_1v_8q.ini");
}
static void m_resolve(struct omcid_cfg *c, const struct mkv *uci, const struct mkv *env)
{
	struct omcid_cfg_io io = { NULL, m_uci, m_env, m_file, NULL, 0 };
	g_uci = uci;
	g_env = env;
	omcid_cfg_resolve(c, 0, &io);
}

/* the persona member omcid.json renders for a resolved configuration, into buf; false on an overflow */
static bool m_render(const struct omcid_cfg *c, char *buf, u32 cap)
{
	static const struct omcid_opts o = { .omcc = 160 };
	struct omcid_rbjson j;
	strbuf sb;
	const struct omcid_rb_ops *rb;
	sb_init(&sb, buf, cap);
	rb = omcid_rbjson_init(&j, &sb, true);
	rb->table_open(rb->u, NULL);
	omcid_profile_render(rb, c, &o);
	rb->table_close(rb->u);
	return !sb.overflow;
}

static void t_mode_config(void)
{
	static struct omcid_cfg c;
	/* the household's shape: the stick's identity, a PTIN serial configured (cloned from the operator's ONT) */
	static const struct mkv hh[] = { { "gpon.onu.vendor_id", "HWTC" }, { "gpon.onu.equipment_id", "MA5671A-G1" },
					 { "gpon.onu.nSerial", "PTIN0000A001" }, { NULL, NULL } };
	static const struct mkv fac[] = { { "gSerial", "HWTC0000B002" }, { NULL, NULL } };
	static const struct mkv own_env[] = { { "nSerial", "HWTC0000B002" }, { "gSerial", "HWTC0000B002" }, { NULL, NULL } };
	static const struct mkv veip[] = { { "gpon.onu.uni_type", "veip" }, { "gpon.onu.pon_slot", "3" }, { NULL, NULL } };
	static const struct mkv cloned[] = { { "gpon.onu.nSerial", "HWTC0000C003" }, { NULL, NULL } };
	static const struct mkv hexsn[] = { { "gpon.onu.nSerial", "485754430000b002" }, { NULL, NULL } };
	static const struct mkv fgw6[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" }, { NULL, NULL } };
	static const struct mkv omcc_own[] = { { "gpon.onu.omcc_version", "160" }, { NULL, NULL } };
	static const struct mkv omcc_130[] = { { "gpon.onu.omcc_version", "130" }, { NULL, NULL } };
	static const struct mkv omcc_bad[] = { { "gpon.onu.omcc_version", "138" }, { NULL, NULL } };

	m_resolve(&c, hh, fac);
	expect(c.prof.base == NULL && str_eq(c.serial_prefix, "PTIN") && c.tmpl_src == OMCID_SRC_AUTO && c.id.omcc == -1 &&
	       omcid_prof_from(&c.prof, "omcc") == OMCID_BY_MODULE && c.prof.unsupported == OMCID_UNSUP_DEFAULT,
	       "mode config: the household (HWTC / MA5671A-G1, a PTIN serial) -> no device: the default policy; maker from the "
	       "serial PTIN; the OMCC version omcid runs");
	{
		static char buf[OMNG_PERSONA_DOC_MAX];   /* (persona.json's bound: the member holds cells[] since part O5a (4)) */
		bool ok = m_render(&c, buf, sizeof buf);
		/* PTIN names no family — the code is said, the family null */ /*@ W1414 (part I3) */
		expect(ok && omcid_test_cell_in_force(buf, "unsupported", "\"value\":\"default\"") &&
		       strstr(buf, "\"serial_maker_code\":\"PTIN\"") &&
		       strstr(buf, "\"family\":null") && !strstr(buf, "\"own\"") && !strstr(buf, "0000A001") && !strstr(buf, "B002"),
		       "mode config: persona.json says the rule and the serial's maker code PTIN, which names no family (W1414) — never "
		       "the rest of the serial");
		if (!strstr(buf, "\"serial_maker_code\":\"PTIN\""))
			SAY("  %s\n", buf);
		m_resolve(&c, cloned, fac);
		ok = m_render(&c, buf, sizeof buf);
		expect(ok && strstr(buf, "\"by\":\"serial\"") && strstr(buf, "\"serial_maker_code\":\"HWTC\"") &&
		       strstr(buf, "\"maker\":\"Huawei\"") && strstr(buf, "\"answers\":\"strict\"") && !strstr(buf, "0000C003") &&
		       !strstr(buf, "B002"), "mode config: omcid.json says the family a serial's maker code names and who chose it (the "
		       "serial: HWTC -> huawei) — never the rest of the serial");
	}
	/* the stick's OWN serial is a Huawei ONT's — the huawei stack, its OMCC 0x85
	 * presented; the module's template and layout stay (a stack never shapes the MIB) */ /*@ TASKS #707 (the user, 2026-11-05) */
	m_resolve(&c, veip, own_env);
	expect(c.prof.base == NULL && c.prof.matched == NULL && str_eq(c.serial_prefix, "HWTC") && c.prof.family &&
	       str_eq(c.prof.family->name, "huawei") && c.prof.family_by == OMCID_FAM_SERIAL && c.tmpl_src == OMCID_SRC_AUTO &&
	       str_eq(c.tmpl, "/etc/mibs/data_1v_8q.ini") && c.xf.slot == 3 && c.id.omcc == 0x85 &&
	       omcid_prof_from(&c.prof, "omcc") == OMCID_BY_FAMILY && c.omcc_src == OMCID_SRC_DEFAULT,
	       "mode config: the env's nSerial equal to gSerial (the stick's own) -> the Huawei stack, OMCC 0x85 presented, no "
	       "device; its template and layout stay");
	m_resolve(&c, NULL, fac);
	expect(c.prof.base == NULL && c.prof.family && str_eq(c.prof.family->name, "huawei") && c.id.omcc == 0x85,
	       "mode config: no serial configured anywhere but the factory one -> the Huawei stack, not the MA5671A");
	{
		static const struct mkv named[] = { { "gpon.onu.mib_file", "data_1g_8q_us1280_ds512.ini" }, { NULL, NULL } };
		m_resolve(&c, named, fac);
		expect(c.prof.base == NULL && c.tmpl_src == OMCID_SRC_UCI && c.prof.shape[OMCID_SH_TEMPLATE].from == OMCID_BY_UNIT && c.id.omcc == 0x85,
		       "mode config: a named template (gpon.onu.mib_file) keeps the stack's presented OMCC");
	}
	{
		/* an ANSWER persona (no template of its own: the ZTE F601, chosen by its identity) applies with any template
		 * and keeps the module's template and layout options */ /*@ W1079 */
		static const struct mkv z_veip[] = { { "gpon.onu.vendor_id", "ZTEG" }, { "gpon.onu.equipment_id", "F601" },
						     { "gpon.onu.uni_type", "veip" }, { "gpon.onu.pon_slot", "3" }, { NULL, NULL } };
		static const struct mkv z_plain[] = { { "gpon.onu.vendor_id", "ZTEG" }, { "gpon.onu.equipment_id", "F601" }, { NULL, NULL } };
		static const struct mkv z_named[] = { { "gpon.onu.vendor_id", "ZTEG" }, { "gpon.onu.equipment_id", "F601" },
						      { "gpon.onu.mib_file", "data_1g_8q_us1280_ds512.ini" }, { NULL, NULL } };
		/* the G-010G-R is a TEMPLATE device now (its MIB upload as CIG's MecMgr gives an ISAM) */ /*@ TASKS #748 (W1171) */
		static const struct mkv g_veip[] = { { "gpon.onu.vendor_id", "ALCL" }, { "gpon.onu.equipment_id", "G-010G-R" },
						     { "gpon.onu.uni_type", "veip" }, { "gpon.onu.pon_slot", "3" }, { NULL, NULL } };
		static const struct mkv g_pptp[] = { { "gpon.onu.vendor_id", "ALCL" }, { "gpon.onu.equipment_id", "G-010G-R" },
						     { "gpon.onu.uni_type", "pptp" }, { "gpon.onu.pon_slot", "3" }, { NULL, NULL } };
		static const struct mkv g_named[] = { { "gpon.onu.vendor_id", "ALCL" }, { "gpon.onu.equipment_id", "G-010G-R" },
						      { "gpon.onu.mib_file", "data_1g_8q_us1280_ds512.ini" }, { NULL, NULL } };
		const struct omcid_persona *z = omcid_persona_find("zte_f601"), *g = omcid_persona_find("g010g_r");
		m_resolve(&c, z_veip, fac);
		expect(z && !omcid_persona_shape(z) && c.prof.base == z && c.tmpl_src == OMCID_SRC_AUTO &&
		       str_eq(c.tmpl, "/etc/mibs/data_1v_8q.ini") && c.xf.slot == 3 && c.prof.shape[OMCID_SH_TEMPLATE].from == OMCID_BY_MODULE,
		       "mode config: an answer persona (the ZTE F601's identity) keeps the module's template and layout");
		/* the device names its own stack — the F601 the zte one, whatever the serial's maker (here HWTC) */ /*@ W1189 (R2) */
		expect(c.prof.family && str_eq(c.prof.family->name, "zte") && c.prof.family_by == OMCID_FAM_MODEL && c.id.omcc == 0xa2 &&
		       omcid_prof_from(&c.prof, "omcc") == OMCID_BY_MODEL,
		       "mode config: the device's own stack comes before the serial maker's (the F601: zte, not huawei's OMCC — the "
		       "F601's own 0xA2, W1327)");
		m_resolve(&c, z_plain, fac);
		expect(z && c.prof.base == z && c.tmpl_src == OMCID_SRC_AUTO && str_eq(c.tmpl, "/etc/mibs/data_1g_8q_us1280_ds512.ini") &&
		       !c.prof.shape_device,
		       "mode config: an answer persona with no port type set: the module's automatic template (the F601 states none)");
		m_resolve(&c, z_named, fac);
		expect(z && c.prof.base == z && c.tmpl_src == OMCID_SRC_UCI,
		       "mode config: an answer persona applies with a named template (gpon.onu.mib_file)");
		/*@ W1334 §5.6 R4 (part O4a): the owner's uni_type and pon_slot win under any base — his PPTP is the G-010G-R's own port
		 * type (its router point 11: kept, C3), his slot transforms its text; his VEIP is another: the module's VEIP template */
		m_resolve(&c, g_pptp, fac);
		expect(g && omcid_persona_shape(g) && c.prof.base == g && str_eq(c.tmpl, "persona:g010g_r") && c.id.omcc == 0xa0 &&
		       c.id.tm == 2 && c.prof.shape_device && c.xf.slot == 3 && !c.xf.prx126,
		       "mode config: the G-010G-R's identity -> its own template (persona:g010g_r), OMCC 0xA0 and option 2 presented, "
		       "the owner's PPTP (its own port type) kept and his slot over the text");
		m_resolve(&c, g_veip, fac);
		expect(g && c.prof.base == g && str_eq(c.tmpl, "/etc/mibs/data_1v_8q.ini") && c.tmpl_src == OMCID_SRC_AUTO &&
		       !c.prof.shape_device && c.xf.slot == 3 && c.id.omcc == 0xa0 && c.id.tm == 2 &&
		       c.prof.why[omcid_prof_slot(0, OMCID_PEV_MODEL)][OMCID_PF_SINK] == OMCID_PW_SHAPE,
		       "mode config: the owner's VEIP over the G-010G-R's PPTP text: the module's VEIP template with his slot, the device "
		       "in force (OMCC 0xA0, option 2), its sinks not");
		/*@ W1189 (R4): a named template replaces the SHAPE only — the device stays in force (its answer facts, its presented
		 * values); its shape-bound facts (the sinks, the router point) do not apply. Until r680 it set the device aside whole */
		m_resolve(&c, g_named, fac);
		expect(g && c.prof.base == g && c.tmpl_src == OMCID_SRC_UCI && !c.prof.shape_device &&
		       c.prof.shape[OMCID_SH_TEMPLATE].from == OMCID_BY_UNIT && c.id.omcc == 0xa0 && c.id.tm == 2 &&
		       !omcid_prof_in(&c.prof, OMCID_PF_SINK, 0, OMCID_PEV_MODEL) &&
		       c.prof.why[omcid_prof_slot(0, OMCID_PEV_MODEL)][OMCID_PF_SINK] == OMCID_PW_SHAPE &&
		       omcid_prof_in(&c.prof, OMCID_PF_KNOWN, 0, OMCID_PEV_MODEL) && omcid_prof_in(&c.prof, OMCID_PF_POLICY, 0, OMCID_PEV_MODEL),
		       "mode config: a named template replaces the G-010G-R's shape only: the device stays in force, its sinks do not "
		       "apply");
	}
	/* the owner's explicit OMCC version always wins over the stack's; a refused one is ignored, as if empty */
	m_resolve(&c, omcc_own, fac);
	expect(c.id.omcc == -1 && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_UNIT && c.omcc_src == OMCID_SRC_UCI && c.prof.family &&
	       str_eq(c.prof.family->name, "huawei"), "mode config: the owner's omcc_version 160 wins over the Huawei "
	       "stack's 0x85 (presented: the one omcid runs)");
	m_resolve(&c, omcc_130, fac);
	expect(c.id.omcc == -1 && c.omcc_src == OMCID_SRC_UCI, "mode config: the owner's omcc_version 130 (what the stock firmware "
	       "sent for an unknown code) wins over the stack's");
	m_resolve(&c, omcc_bad, fac);
	expect(c.omcc_bad && c.omcc_src == OMCID_SRC_DEFAULT && c.id.omcc == 0x85 && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_FAMILY,
	       "mode config: a refused omcc_version (138) is ignored, as if empty -> the stack's 0x85 is presented");
	{
		/* a serial cloned into the env (fw_setenv nSerial, the stock-era way): the env's nSerial is the one in use */
		static const struct mkv env_clone[] = { { "nSerial", "PTIN0000A001" }, { "gSerial", "HWTC0000B002" }, { NULL, NULL } };
		m_resolve(&c, NULL, env_clone);
		expect(c.prof.base == NULL && str_eq(c.serial_prefix, "PTIN") && c.id.omcc == -1,
		       "mode config: a serial cloned into the env's nSerial is the one in use -> PTIN, not the stick's own");
	}
	m_resolve(&c, cloned, fac);
	expect(c.prof.base == NULL && str_eq(c.serial_prefix, "HWTC") && c.prof.family &&
	       str_eq(c.prof.family->name, "huawei") && c.id.omcc == 0x85,
	       "mode config: a cloned HWTC serial -> the Huawei stack (maker consensus), as the factory one");
	m_resolve(&c, hh, fac);
	expect(c.prof.base == NULL && c.prof.family == NULL && c.prof.family_by == OMCID_FAM_NONE && c.prof.nlayer == 0,
	       "mode config: the household's PTIN serial -> no family (W1414: PTIN names none), no layer: omcid's own answers");
	m_resolve(&c, hexsn, fac);
	expect(c.prof.base == NULL && str_eq(c.serial_prefix, "HWTC") && c.prof.family &&
	       str_eq(c.prof.family->name, "huawei"), "mode config: the 16-hex notation of an HWTC serial -> HWTC");
	m_resolve(&c, fgw6, own_env);
	expect(c.prof.base == omcid_persona_find("fgw6") && c.id.omcc == 134 && omcid_prof_from(&c.prof, "omcc") == OMCID_BY_MODEL &&
	       c.prof.family && str_eq(c.prof.family->name, "broadcom") && c.prof.family_by == OMCID_FAM_MODEL,
	       "mode config: an identity a persona names comes first (the FGW6), its own stack and its OMCC over the serial's");
	m_resolve(&c, NULL, NULL);
	expect(c.prof.base == NULL && !c.serial_prefix[0] && c.prof.family == NULL && c.id.omcc == -1,
	       "mode config: no serial known -> the default policy, no stack");
	{
		static struct omcid_cfg a;
		omcid_cfg_resolve(&a, OMCID_OPT_P, NULL);   /* a start from the command line (from_uci false) */
		expect(a.prof.base == NULL && a.prof.family == NULL && a.prof.unsupported == OMCID_UNSUP_DEFAULT && !omcid_test_pol_words(&a.prof.policy),
		       "mode config: a command-line start -> the default policy");
	}
}
OMCID_UTEST(t_mode_config);

/* ------------------------------------------------------------------------------------------------ the answers */
static struct omci_ctx C;
static struct mib M;
static struct cap K;
static u16 g_tci = 0x6000;
static u32 g_fail_cmd;                 /* the request the fake driver refuses (0 = none) */
static u32 g_issued;

static int md_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	u32 *w = (u32 *)data;
	g_issued++;
	if (g_fail_cmd && cmd == g_fail_cmd)
		return -1;   /* the driver refuses it (a GPE table full) */
	switch (cmd) {
	case OMCID_IOC_GPE_TAGGING_FILTER_CREATE:
		w[0] = 3;
		return 0;
	case OMCID_IOC_GPE_TAGGING_FILTER_DELETE:
	case OMCID_IOC_GPE_EXT_VLAN_GET:
	case OMCID_IOC_GPE_EXT_VLAN_SET:
	case OMCID_IOC_GPE_EXT_VLAN_CUSTOM_GET:
	case OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET:
	case OMCID_IOC_GPE_PARSER_CFG_GET:
	case OMCID_IOC_GPE_PARSER_CFG_SET:
	case OMCID_IOC_GPE_SCE_CONSTANTS_GET:
	case OMCID_IOC_GPE_SCE_CONSTANTS_SET:
		if ((cmd >> 29) & 2u)
			memset(data, 0, size);
		return 0;
	default:
		return cap_issue(ctx, cmd, data, size);
	}
}

static void mfix(const struct omcid_persona *p)
{
	omcid_olt_reset();            /* no OLT kept (a new process) */ /*@ W1344 */
	omcid_test_persona_set(NULL);
	omcid_test_persona_set(p);
	omcid_test_stack_set(NULL);   /* a test that wants a stack sets it after mfix */ /*@ W1091 */
	mib_init(&M);
	cap_ctx(&C, &M, &K);
	K.fake = true;
	g_fail_cmd = 0;
	C.dev_issue = md_issue;
	omcid_omcc_version_set(0xa0);
	omci_tbl_clock_set(NULL);
	omcid_svc_doc_at(NULL);
	omcid_svc_init(&C);
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	(void)mib_me_create(&M, 11, 0x0101, NULL);
	(void)omci_map_explicit(&C, OMCI_MAP_PPTPETHUNI, 0x0101, 0);
	(void)mib_me_create(&M, 256, 0, NULL);
	(void)mib_me_create(&M, 257, 0, NULL);
}

static struct omci_msg g_r;
static u8 g_rsp[OMCI_FRAME_MAX];
static u8 msend(u8 action, u16 cls, u16 inst, const u8 *c, u32 n)
{
	int rc = xfer(&C, &M, g_tci++, action, cls, inst, c, n, g_rsp, &g_r);
	return rc == 0 && g_r.content_len ? g_r.content[0] : 0xff;
}
static u8 get1(u16 cls, u16 inst, u16 mask)
{
	u8 c[2];
	set_be16(c, mask);
	return msend(OMCI_ACT_GET, cls, inst, c, 2);
}
static void bport(u16 bp)
{
	u8 c[17];
	msbp_content(c, 1, 0, 0x8000, 0, 300);
	(void)msend(OMCI_ACT_CREATE, 45, 1, c, 17);
	mbpcd_content(c, 1, 1, 0x0101, 0);
	c[2] = 1;
	expect(msend(OMCI_ACT_CREATE, 47, bp, c, 14) == 0, "mode: fixture bridge port");
}
static u8 f84(u16 inst, u16 vid, u8 op)
{
	u8 c[26];
	memset(c, 0, sizeof c);
	set_be16(c, vid);
	c[24] = op;
	c[25] = 1;
	return msend(OMCI_ACT_CREATE, 84, inst, c, 26);
}

/*@ the W1066 corpus refusals: [0] Create 292, [1] Create 84 with no ME 47, [2] Set of PPTP 0x0102 (absent), [3] a refused
 * value on an ME the module has (ME 84 forward operation 0x40), [4] the Get of the PPTP just Set */
static void refusals(u8 out[5])
{
	u8 c[32];
	memset(c, 0, sizeof c);
	set_be16(c, 7);
	out[0] = msend(OMCI_ACT_CREATE, 292, 0x0101, c, 2);
	out[1] = f84(0x0e01, 100, 0x10);
	memset(c, 0, sizeof c);
	c[0] = 0x81; c[3] = 0x06; c[4] = 0x60;
	out[2] = msend(OMCI_ACT_SET, 11, 0x0102, c, 5);
	bport(0x0101);
	(void)f84(0x0101, 100, 0x10);
	memset(c, 0, sizeof c);
	c[0] = 0x40; c[2] = 0x40;
	out[3] = msend(OMCI_ACT_SET, 84, 0x0101, c, 3);
	out[4] = get1(11, 0x0102, 0x8000);
}

static void t_mode_strict(void)
{
	static const char *const names[] = { "ma5671a_own" };
	u8 got[5];
	u32 total = 0;
	for (u32 i = 0; i < ARRAY_LEN(names); i++) {
		char what[160];
		mfix(omcid_persona_find(names[i]));
		refusals(got);
		snprintf(what, sizeof what, "mode strict: %s answers as before the default policy (292 4, 84 with no 47 3, absent "
			 "PPTP 5, refused value 3, the PPTP's Get 5), nothing stored, nothing in the accept record", names[i]);
		expect(got[0] == OMCI_MR_UNKNOWN_ME && got[1] == OMCI_MR_PARAM_ERR && got[2] == OMCI_MR_UNKNOWN_ME_INST &&
		       got[3] == OMCI_MR_PARAM_ERR && got[4] == OMCI_MR_UNKNOWN_ME_INST && omcid_accept_stored(NULL) == 0 &&
		       omcid_persona_notes(NULL, &total) == 0 && total == 0, what);
		if (got[0] != OMCI_MR_UNKNOWN_ME || got[3] != OMCI_MR_PARAM_ERR)
			SAY("  %s: %u %u %u %u %u\n", names[i], got[0], got[1], got[2], got[3], got[4]);
	}
	mfix(NULL);
	refusals(got);
	expect(got[0] == 0 && got[1] == 0 && got[2] == 0 && got[3] == 0 && got[4] == 0 && omcid_accept_stored(NULL) == 4,
	       "mode strict: (the same requests under the default policy are answered done, stored and read back)");
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_mode_strict);

/* ------------------------------------------------------------------------------------------------ coherence */
static void t_mode_coherence(void)
{
	u8 c[32];
	mfix(NULL);
	memset(c, 0, sizeof c);
	c[0] = 0x81; c[2] = 0; c[3] = 0x06; c[4] = 0x60;                       /* PPTP attrs 1 + 8: type 0, MFS 1632 */
	expect(msend(OMCI_ACT_SET, 11, 0x0102, c, 5) == OMCI_MR_OK && omcid_accept_kind(11, 0x0102, NULL) == 2,
	       "mode coherence: a Set of PPTP 0x0102 the module lacks -> 0 (configured)");
	expect(get1(11, 0x0102, 0x0100) == OMCI_MR_OK && get_be16(g_r.content + 1) == 0x0100 && get_be16(g_r.content + 3) == 0x0660,
	       "mode coherence: its Get reads back what was set (MFS 1632) — never Set 0 / Get 5");
	memset(c, 0, sizeof c);
	c[0] = 0x80; c[2] = 0x55;
	expect(msend(OMCI_ACT_SET, 65302, 0, c, 3) == OMCI_MR_OK && get1(65302, 0, 0x8000) == OMCI_MR_OK &&
	       get_be16(g_r.content + 1) == 0x8000 && g_r.content[3] == 0x55,
	       "mode coherence: a class omcid lacks, Set then Get of that mask -> the bytes as set");
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_mode_coherence);

/* ------------------------------------------------------------------------------------------------ probes */
static bool noted(u16 cls, u16 inst, u8 action, u8 result)
{
	const struct omcid_persona_note *nt;
	u32 n = omcid_persona_notes(&nt, NULL);
	for (u32 i = 0; i < n; i++)
		if (nt[i].cls == cls && nt[i].inst == inst && nt[i].action == action && nt[i].result == result)
			return true;
	return false;
}
/*@ the last answer's content bytes from `from` on are all 0 (TASKS #748: MecMgr's refusals carry nothing else) */
static bool zero_after(u32 from)
{
	for (u32 i = from; i < g_r.content_len; i++)
		if (g_r.content[i])
			return false;
	return g_r.content_len > from;
}

static void t_mode_probe(void)
{
	u8 c[4] = { 0 };
	mfix(NULL);
	expect(get1(11, 0x0103, 0x0100) == OMCI_MR_OK && get_be16(g_r.content + 1) == 0x0100 && get_be16(g_r.content + 3) == 0 &&
	       omcid_accept_kind(11, 0x0103, NULL) == 0 && noted(11, 0x0103, OMCI_ACT_GET, OMCI_MR_UNKNOWN_ME_INST),
	       "mode probe: a Get of a PPTP nobody created -> 0 with its layout's defaults, not stored, recorded (omcid's 5)");
	expect(get1(441, 0, 0x8000) == OMCI_MR_OK && get_be16(g_r.content + 1) == 0 && noted(441, 0, OMCI_ACT_GET, OMCI_MR_UNKNOWN_ME),
	       "mode probe: a Get of a class omcid lacks (ME 441, no Nokia OLT) -> 0 with no attribute, recorded (omcid's 4)");
	expect(msend(OMCI_ACT_TEST, 11, 0x0103, c, 0) == OMCI_MR_OK && noted(11, 0x0103, OMCI_ACT_TEST, OMCI_MR_UNKNOWN_ME_INST),
	       "mode probe: a Test of it -> 0, recorded");
	/* a refusal is the STOCK ONT's (the device / the stack in force), never the OLT's maker's */ /*@ W1091 */
	omcid_test_olt_row(&M, "ALCL", NULL);
	expect(get1(441, 1, 0x8000) == OMCI_MR_OK, "mode probe: ME 441 behind a Nokia (ALCL) OLT, no stock-ONT data -> faked (the "
	       "OLT's maker decides nothing)");
	mfix(omcid_persona_find("g010g_r"));
	expect(get1(441, 0, 0x8000) == OMCI_MR_UNKNOWN_ME && !noted(441, 0, OMCI_ACT_GET, OMCI_MR_UNKNOWN_ME),
	       "mode probe: the Nokia G-010G-R (its firmware has no ME 441) -> 4, omcid's own (CIG's byte for byte, W936)");
	/* absent_instance_5 — an instance the G-010G-R does not hold, of a class it
	 * has, is refused 5 (never faked, never stored); unknown_class_4 — a class outside its class set is refused 4, whatever
	 * the module holds of it */ /*@ TASKS #748 (W1171, CIG MecMgr run offline) */
	expect(get1(65296, 0, 0x8000) == OMCI_MR_UNKNOWN_ME_INST && zero_after(1) && !noted(65296, 0, OMCI_ACT_GET, OMCI_MR_UNKNOWN_ME),
	       "mode probe: a Get of an ALU class instance the G-010G-R's MIB does not hold (65296 #0 outside its template) -> 5, "
	       "not faked (MecMgr: 46 #0, 65305 #0x0102)");
	expect(get1(11, 0x0103, 0x0100) == OMCI_MR_UNKNOWN_ME_INST && omcid_accept_kind(11, 0x0103, NULL) == 0,
	       "mode probe: a Get of a PPTP the G-010G-R does not hold -> 5 (a probe is not faked)");
	expect(msend(OMCI_ACT_SET, 6, 0xff01, (const u8 *)"\x04\x00\x00", 3) == OMCI_MR_UNKNOWN_ME_INST &&
	       omcid_accept_kind(6, 0xff01, NULL) == 0,
	       "mode probe: a Set of an absent circuit pack -> 5, nothing stored (MecMgr: Set 6 #0xff01 -> 5)");
	expect(msend(OMCI_ACT_DELETE, 45, 5, c, 0) == OMCI_MR_UNKNOWN_ME_INST,
	       "mode probe: a Delete of an absent MAC bridge -> 5 (MecMgr), not 'the state holds'");
	expect(get1(336, 0, 0x8000) == OMCI_MR_UNKNOWN_ME && zero_after(1), "mode probe: a class omcid has and the G-010G-R "
	       "lacks (336) -> 4, every other byte 0 (MecMgr: no libmib table)");
	expect(get1(287, 0, 0x8000) == OMCI_MR_UNKNOWN_ME && zero_after(1),
	       "mode probe: ME 287 (the OMCI ME omcid serves itself) -> 4 under the G-010G-R (MecMgr answers the ISAM's Get 4)");
	/*@ TASKS #781: the rest of the self-description classes under the G-010G-R in its ALU mode — the ISAM's Get next of 287 (MecMgr,
	 * W1171's harness on sudo's r677 session: sequence 0-6 -> 4, every other byte 0); 288 (libmib has no table of it) and 289
	 * (libmib's only table of it is Huawei-type HwVoipImageOld, not taken in ALU mode): MecMgr's receive path answers a class
	 * MIB_GetTableIndexByClassId finds no table of 4 (@0x4c8754-0x4c889c) */
	{
		u8 gn[4] = { 0x80, 0x00, 0x00, 0x00 };
		expect(msend(OMCI_ACT_GET_NEXT, 287, 0, gn, 4) == OMCI_MR_UNKNOWN_ME && zero_after(1),
		       "mode probe: the ISAM's Get next of ME 287 -> 4 under the G-010G-R, every other byte 0 (MecMgr's answer)");
	}
	expect(get1(288, 2, 0x8000) == OMCI_MR_UNKNOWN_ME && zero_after(1) && get1(289, 0x0002, 0x8000) == OMCI_MR_UNKNOWN_ME &&
	       zero_after(1),
	       "mode probe: ME 288 / 289 at instances omcid's own classes serve -> 4 under the G-010G-R in ALU mode, every other "
	       "byte 0 (libmib: no table of 288; 289 only Huawei-type)");
	{
		u8 sc[3] = { 0x40, 0x00, 0x01 };
		expect(msend(OMCI_ACT_SET, 336, 0, sc, 3) == OMCI_MR_UNKNOWN_ME && omcid_accept_kind(336, 0, NULL) == 0,
		       "mode probe: a Set of 336 -> 4, nothing stored or carried out");
	}
	expect(msend(OMCI_ACT_CREATE, 441, 1, c, 0) == OMCI_MR_UNKNOWN_ME && omcid_accept_kind(441, 1, NULL) == 0,
	       "mode probe: a Create of a class the G-010G-R lacks (441) -> omcid's 4, nothing stored");
	/* its layout comes from its libmib table (CesServProf, created by the OLT): an ME of the persona's class, not the
	 * default policy's store (the answers are the same) */ /*@ W1297 */
	expect(msend(OMCI_ACT_CREATE, 21, 0x0101, c, 0) == OMCI_MR_OK && omcid_accept_kind(21, 0x0101, NULL) == 0 &&
	       mib_me_find(&M, 21, 0x0101) && omcid_persona_lib_of(mib_me_find(&M, 21, 0x0101)->cls),
	       "mode probe: a Create of a class the G-010G-R has and omcid lacks (21, CES service profile) -> done, an ME of "
	       "the persona's class (its libmib layout)");
	expect(get1(21, 0x0101, 0x8000) == OMCI_MR_OK && get1(21, 0x0102, 0x8000) == OMCI_MR_UNKNOWN_ME_INST,
	       "mode probe: what the OLT created reads back (MecMgr: Get 21 #0x0101 -> 0); another instance -> 5");
	/*@ W1320: absent_instance_5 never answers a Create (the quirk's DATA: CIG's MecMgr and the Realtek stack check no instance on a
	 * Create). Since W1297 the G-010G-R lays out every class of its own (21 above is an ME of its class, not the default policy's
	 * store), so a Create reaches the accept path only for a class the stock ONT knows that no layout describes — the D-Link
	 * DPN-FX3060V (the Realtek stack's class set, the same quirk) and ME 58: kept as the default policy keeps it, never 5 */
	mfix(omcid_persona_find("dlink_dpn_fx3060v"));
	expect(!mib_class_lookup(&M, 58) && msend(OMCI_ACT_CREATE, 58, 0x0101, c, 0) == OMCI_MR_OK &&
	       omcid_accept_kind(58, 0x0101, NULL) == 1,
	       "mode probe: a Create of a class the D-Link knows and nothing lays out (58, voice service profile) -> done, stored "
	       "(absent_instance_5 is never a Create's answer)");
	mfix(NULL);
	omcid_test_stack_set(omcid_persona_family_of("HWTC"));
	expect(get1(441, 0, 0x8000) == OMCI_MR_UNKNOWN_ME, "mode probe: a cloned Huawei serial (no Huawei stack has ME 441) -> 4");
	expect(get1(350, 0, 0x0200) == OMCI_MR_OK && get_be16(g_r.content + 1) == 0x0200 && g_r.content[3] == 0,
	       "mode probe: Huawei ME 350 attribute 7 -> 00 0200 00 (the maker's MIB value, W942: what the Huawei OLT accepts)");
	expect(get1(350, 0, 0x0004) == OMCI_MR_OK && get_be16(g_r.content + 3) == 0x0108 && get_be16(g_r.content + 5) == 0x0108,
	       "mode probe: ME 350 attribute 14 -> 01080108 (Huawei's MA5671A default)");
	expect(get1(373, 0, 0x0004) == OMCI_MR_OK && g_r.content[3] == 3, "mode probe: Huawei ME 373 attribute 14 -> 3");
	expect(msend(OMCI_ACT_CREATE, 350, 1, c, 0) == OMCI_MR_NOT_SUPPORTED &&
	       msend(OMCI_ACT_SET, 373, 0, (const u8 *)"\x00\x04\x01", 3) == OMCI_MR_NOT_SUPPORTED,
	       "mode probe: a Create of 350 / a Set of 373 -> 2 (no handler: 16 of 16 Huawei stacks), nothing stored");
	expect(omcid_accept_kind(350, 1, NULL) == 0 && omcid_accept_kind(373, 0, NULL) == 0,
	       "mode probe: the Huawei refusals store nothing");
	omcid_test_stack_set(NULL);
	omcid_test_olt_row(&M, "ZTEG", NULL);
	expect(msend(OMCI_ACT_TEST, 247, 1, c, 0) == OMCI_MR_OK, "mode probe: ME 247's Test behind a ZTE OLT, no stock-ONT data -> "
	       "faked");
	mfix(omcid_persona_find("zte_f601"));
	expect(msend(OMCI_ACT_TEST, 247, 1, c, 0) != OMCI_MR_OK && !noted(247, 1, OMCI_ACT_TEST, OMCI_MR_UNKNOWN_ME_INST) &&
	       !noted(247, 1, OMCI_ACT_TEST, OMCI_MR_UNKNOWN_ME),
	       "mode probe: the ZTE F601 (it refuses ME 247's Test) keeps omcid's answer, not recorded");
	{   /*@ (W1443 PF: the F601's rows in force — say what a Get of its 247 #0 attribute 3 gets now) */
		u8 r247 = get1(247, 0, 0x2000);
		SAY("    mode probe: a Get of ME 247 #0 attribute 3 under the F601 -> result %u\n", (unsigned)r247);
		expect(r247 == OMCI_MR_OK, "mode probe: a Get of ME 247 under the F601 is answered (no refusal row names it)");
	}
	mfix(omcid_persona_find("ma5671a_own"));
	expect(get1(11, 0x0103, 0x0100) == OMCI_MR_UNKNOWN_ME_INST && get1(441, 0, 0x8000) == OMCI_MR_UNKNOWN_ME &&
	       omcid_persona_notes(NULL, NULL) == 0, "mode probe: the strict ma5671a_own (chosen by name) fakes nothing");
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_mode_probe);

/* ------------------------------------------------------------------------------------------------ resource refusal */
/*@ a Set of an existing ME 84's filter list: its update deletes the old GPE tagging filter and creates the new one — a
 * refused create is the class's 3 (stock2 vtfd_update -13; dp_set: update failure -> 3 + the whole mask). (Its CREATE
 * ignores the update's result, as stock2's init does @0x424c72: no refusal there to report — omcid_me_vlan.c.) */
static u8 set84(u16 inst, u16 vid)
{
	u8 c[26];
	memset(c, 0, sizeof c);
	c[0] = 0x80;
	set_be16(c + 2, vid);
	return msend(OMCI_ACT_SET, 84, inst, c, 26);
}

static u8 full_table_set(const struct omcid_persona *p)
{
	u8 r;
	mfix(p);
	bport(0x0101);
	expect(f84(0x0101, 100, 0x10) == OMCI_MR_OK, "mode: fixture ME 84");
	g_fail_cmd = OMCID_IOC_GPE_TAGGING_FILTER_CREATE;
	r = set84(0x0101, 200);
	g_fail_cmd = 0;
	return r;
}

static long low_mem(void *user)
{
	(void)user;
	return 1;   /* kB available: under any floor */
}

static void t_mode_resource(void)
{
	const struct omcid_persona_refusal *rf;
	u32 total = 0, n;
	u8 r_def, r_strict, r_pro;
	/* the default policy */
	r_def = full_table_set(NULL);
	n = omcid_persona_refusals(&rf, &total);
	expect(r_def == OMCI_MR_PARAM_ERR && omcid_accept_kind(84, 0x0101, NULL) == 0 && omcid_accept_stored(NULL) == 0 &&
	       n == 1 && total == 1 && rf[0].cls == 84 && rf[0].inst == 0x0101 && rf[0].action == OMCI_ACT_SET &&
	       rf[0].cause == OMCID_RES_DRIVER && rf[0].result == r_def,
	       "mode resource: default policy — the driver has no room -> the class's own refusal (3), not stored, recorded "
	       "(cause driver)");
	if (r_def != OMCI_MR_PARAM_ERR || n != 1)
		SAY("  r_def %u, %u refusals\n", r_def, n);
	expect(f84(0x0e01, 100, 0x10) == OMCI_MR_OK && omcid_accept_kind(84, 0x0e01, NULL) == 1,
	       "mode resource: the next frame starts clean — hardware the module lacks is still answered done");
	{
		static char buf[OMNG_PERSONA_DOC_MAX];   /* (persona.json's bound: the member holds cells[] since part O5a (4)) */
		struct omcid_rbjson j;
		strbuf sb;
		const struct omcid_rb_ops *rb;
		sb_init(&sb, buf, sizeof buf);
		rb = omcid_rbjson_init(&j, &sb, true);
		rb->table_open(rb->u, NULL);
		omcid_test_persona_render(rb);
		rb->table_close(rb->u);
		expect(!sb.overflow && strstr(buf, "\"refused_total\":1") && strstr(buf, "\"cause\":\"driver\"") &&
		       strstr(buf, "\"instance\":257") && strstr(buf, "\"name\":\"VLAN tagging filter data\""),
		       "mode resource: omcid.json persona.refused[] names the item, its instance and the cause");
		if (!strstr(buf, "\"cause\":\"driver\""))
			SAY("  %s\n", buf);
	}
	/* a strict persona: the same answer */
	r_strict = full_table_set(omcid_persona_find("ma5671a_own"));
	expect(r_strict == r_def && omcid_persona_refusals(NULL, &total) == 1 && total == 1,
	       "mode resource: a strict persona refuses it the same way, recorded");
	/* the promiscuous persona: its OEM answers 0, the owner still sees it */
	r_pro = full_table_set(omcid_persona_find("fgw6"));
	n = omcid_persona_refusals(&rf, &total);
	expect(r_pro == OMCI_MR_OK && n == 1 && rf[0].cause == OMCID_RES_DRIVER && rf[0].result == r_def,
	       "mode resource: the promiscuous persona answers 0 (its OEM's rule), the refusal still recorded");
	omcid_test_persona_set(NULL);
	/* the memory floor: a growable table that may not grow marks the cause "memory" (omcid_rows) */
	{
		struct omcid_rows rows;
		memset(&rows, 0, sizeof rows);
		omcid_resource_begin();
		omcid_rows_mem_set(low_mem, NULL);
		expect(omcid_rows_fit(&rows, 1u << 20, "mode test") != 0 && omcid_resource_cause() == OMCID_RES_MEMORY,
		       "mode resource: a table refused at the memory floor marks the cause memory");
		omcid_rows_mem_set(NULL, NULL);
		omcid_rows_free(&rows);
		omcid_resource_begin();
		expect(omcid_resource_cause() == OMCID_RES_NONE, "mode resource: a new frame begins with no cause");
	}
}
OMCID_UTEST(t_mode_resource);

/*@ ------------------------------------------------------------------------------------------------ TASKS #735 (W1159) */
/*@ the requests a Huawei OLT sent that our omcid refused (Laz, Micallan, r660-r677), answered as the Huawei stock ONT answers
 * them under the Huawei stack (an HWTC serial): Create 292 -> 4 (11 of 12 HGU stacks and a Huawei HGU's own log: the class is
 * not there - a refusal row of the stack, never faked), Create 334 with an ANI-G parent -> 0 (a Huawei HGU accepts it,
 * hw_issue119: the default policy stores it, read back by Get current data), Set 278 Policy -> 0 and read back (the
 * stack's classes fact: attribute 3 RW); the same with no stack, and under Huawei's own MA5671A (ma5671a_own), keep omcid's answers */
static void t_mode_huawei(void)
{
	u8 c[32];
	struct me *ts;
	mfix(NULL);
	omcid_test_stack_set(omcid_persona_family_of("HWTC"));
	memset(c, 0, sizeof c);
	set_be16(c, 7);
	expect(msend(OMCI_ACT_CREATE, 292, 0x0101, c, 2) == OMCI_MR_UNKNOWN_ME && omcid_accept_kind(292, 0x0101, NULL) == 0,
	       "mode huawei: Create 292 -> 4, nothing stored (the Huawei ONT has no ME 292)");
	expect(get1(292, 0x0101, 0x8000) == OMCI_MR_UNKNOWN_ME, "mode huawei: a Get of 292 -> 4 (not faked)");
	/* Laz r674 #87373: Control Block = thresholds 0x0000, parent class 263, parent 0x8001 (attribute 2, set by create) */
	memset(c, 0, sizeof c);
	set_be16(c + 2, 263);
	set_be16(c + 4, 0x8001);
	expect(msend(OMCI_ACT_CREATE, 334, 0x0003, c, 16) == OMCI_MR_OK && omcid_accept_kind(334, 0x0003, NULL) == 1,
	       "mode huawei: Create 334 0x0003 under ANI-G 0x8001 -> 0 (a Huawei HGU's answer), stored");
	memset(c, 0, sizeof c);
	set_be16(c, 0x4000);
	expect(msend(OMCI_ACT_GET_CURRENT, 334, 0x0003, c, 2) == OMCI_MR_OK && get_be16(g_r.content + 1) == 0x4000 &&
	       get_be16(g_r.content + 5) == 263 && get_be16(g_r.content + 7) == 0x8001,
	       "mode huawei: its Get current data reads the Control Block back");
	/* ME 278 0xff00 as the template makes it (policy 1), then the OLT's Set of attribute 3 */
	ts = mib_me_create(&M, 278, 0xff00, NULL);
	expect(ts != NULL, "mode huawei: fixture scheduler 0xff00");
	if (!ts)
		return;
	ts->data[4] = 1;
	memset(c, 0, sizeof c);
	c[0] = 0x20; c[2] = 2;
	expect(msend(OMCI_ACT_SET, 278, 0xff00, c, 3) == OMCI_MR_OK && ts->data[4] == 2,
	       "mode huawei: Set 278 0xff00 Policy 2 -> 0, stored (the Huawei stack's access of it: RW; Laz r677 #1764 got 9)");
	expect(get1(278, 0xff00, 0x2000) == OMCI_MR_OK && g_r.content[3] == 2, "mode huawei: Get 278 Policy reads 2 back");
	omcid_test_stack_set(NULL);
	c[2] = 1;
	expect(msend(OMCI_ACT_SET, 278, 0xff00, c, 3) == OMCI_MR_ATTR_FAILED && ts->data[4] == 2,
	       "mode huawei: with no stack the Policy stays read-only (9, not stored)");
	memset(c, 0, sizeof c);
	set_be16(c, 7);
	expect(msend(OMCI_ACT_CREATE, 292, 0x0102, c, 2) == OMCI_MR_OK,
	       "mode huawei: with no stack Create 292 is faked (the default policy: no stock-ONT data)");
	mfix(omcid_persona_find("ma5671a_own"));
	omcid_test_stack_set(omcid_persona_family_of("HWTC"));
	ts = mib_me_create(&M, 278, 0xff00, NULL);
	memset(c, 0, sizeof c);
	c[0] = 0x20; c[2] = 2;
	expect(ts && msend(OMCI_ACT_SET, 278, 0xff00, c, 3) == OMCI_MR_ATTR_FAILED && ts->data[4] == 0,
	       "mode huawei: ma5671a_own (Huawei's MA5671A, the Lantiq omcid) keeps Policy read-only: 9");
	omcid_test_stack_set(NULL);
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_mode_huawei);

/*@ ------------------------------------------------------------------------------------------------ TASKS #686 (W1289) */
/*@ a Get naming an attribute the class does not define (ONU-G attribute 16; ONU-G attribute 1 beside it), as the stock ONT of
 * the persona in force answers it (omcid_me_base.c omcid_get_result): no persona and the CIG / ALCL stack -> G.988's 9 with the
 * attribute in the optional-attribute mask (an I-240G-R recorded); the G-010G-R (quirk get_undefined_attr_9_masks, W1293 /
 * W1296: its MecMgr's SingleGet) -> 9, the attribute mask = the attributes returned, optional = the undefined ones, execution =
 * the defined ones not returned; the
 * Huawei stack -> 9, every mask 0 (an HG8244H recorded); Huawei's own MA5671A (ma5671a_own, the Lantiq omcid) -> stock2's 1,
 * every mask 0; the FGW6 (promiscuous) -> 0 with the attributes it has. A flagged attribute the class DOES define (268's not
 * supported attributes 6 / 8) stays in the execution mask beside the undefined one (stock2's 9 for those) */
static u8 undef_get(u16 cls, u16 inst, u16 mask, u16 *am, u16 *opt, u16 *exec)
{
	u8 res = get1(cls, inst, mask);
	*am = get_be16(g_r.content + 1);
	*opt = get_be16(g_r.content + 28);
	*exec = get_be16(g_r.content + 30);
	return res;
}
static void t_mode_get_undef(void)
{
	static const struct { const char *dev, *serial, *why; u8 res; bool opt, keep; } T[] = {
		{ NULL, NULL, "no persona: G.988's 9, optional mask = the attribute", OMCI_MR_ATTR_FAILED, true, false },
		{ NULL, "ALCL", "the CIG / ALCL stack (its word provisional): 9, optional mask (the I-240G-R)", OMCI_MR_ATTR_FAILED, true,
		  false },
		{ "g010g_r", NULL, "the G-010G-R: 9, optional mask, the attributes returned in the mask (its MecMgr)",
		  OMCI_MR_ATTR_FAILED, true, true },
		{ NULL, "HWTC", "the Huawei stack: 9, every mask 0 (the HG8244H recorded)", OMCI_MR_ATTR_FAILED, false, false },
		{ "ma5671a_own", NULL, "ma5671a_own (the Lantiq omcid): stock2's 1, every mask 0", OMCI_MR_PROC_ERR, false, false },
	};
	char t[200];
	u16 am, opt, exec;
	for (u32 i = 0; i < sizeof T / sizeof T[0]; i++) {
		u8 r1, r2;
		mfix(T[i].dev ? omcid_persona_find(T[i].dev) : NULL);
		if (T[i].serial)
			omcid_test_stack_set(omcid_persona_family_of(T[i].serial));
		r1 = undef_get(256, 0, 0x0001, &am, &opt, &exec);
		snprintf(t, sizeof t, "mode undefined attr: Get ONU-G attr 16 under %s", T[i].why);
		expect(r1 == T[i].res && am == 0 && opt == (T[i].opt ? 0x0001 : 0) && exec == 0, t);
		r2 = undef_get(256, 0, 0x8001, &am, &opt, &exec);
		snprintf(t, sizeof t, "mode undefined attr: Get ONU-G attrs 1 + 16 under %s (the attribute mask %s)", T[i].why,
			 T[i].keep ? "0x8000" : "0");
		expect(r2 == T[i].res && am == (T[i].keep ? 0x8000 : 0) && opt == (T[i].opt ? 0x0001 : 0) && exec == 0 &&
		       (!T[i].keep || !memcmp(g_r.content + 3, mib_me_find(&M, 256, 0)->data, 4)), t);
		snprintf(t, sizeof t, "mode undefined attr: Get ONU-G attr 1 alone under %s -> 0, mask 0x8000", T[i].why);
		expect(undef_get(256, 0, 0x8000, &am, &opt, &exec) == OMCI_MR_OK && am == 0x8000 && opt == 0 && exec == 0, t);
	}
	/* the G-010G-R past the value budget — ONU-G 1 (4 B) + 2 (14 B) fit, 3 (8 B) does not: MecMgr's mask =
	 * the two returned, execution = attribute 3 (validSet & ~succ), optional = attribute 16; with no undefined attribute the
	 * same request answers 0 with the two (result 0 when opt is 0) */ /*@ W1293 / W1296 */
	mfix(omcid_persona_find("g010g_r"));
	expect(undef_get(256, 0, 0xe001, &am, &opt, &exec) == OMCI_MR_ATTR_FAILED && am == 0xc000 && opt == 0x0001 &&
	       exec == 0x2000, "mode undefined attr: the G-010G-R, ONU-G 1-3 + 16 -> 9, mask 0xc000, optional 0x0001, execution 0x2000");
	expect(undef_get(256, 0, 0xe000, &am, &opt, &exec) == OMCI_MR_OK && am == 0xc000 && opt == 0 && exec == 0,
	       "mode undefined attr: the G-010G-R, ONU-G 1-3 -> 0, mask 0xc000 (the budget alone is no failure)");
	/* an attribute OUR class defines that the stock ONT's class LACKS (the G-010G-R's ONU-G lists 1-12, ours 13 too): undefined
	 * there, and MecMgr's walk takes no value of it — the mask names attribute 1 alone, never the undefined 13 */
	expect(undef_get(256, 0, 0x8008, &am, &opt, &exec) == OMCI_MR_ATTR_FAILED && am == 0x8000 && opt == 0x0008 && exec == 0 &&
	       !memcmp(g_r.content + 3, mib_me_find(&M, 256, 0)->data, 4),
	       "mode undefined attr: the G-010G-R, ONU-G 1 + 13 (its class has no 13) -> 9, mask 0x8000, optional 0x0008");
	/* the undefined beside the flagged-but-defined: 268's attributes 6 and 8 are not supported (prop 0x100) */
	mfix(NULL);
	(void)mib_me_create(&M, 268, 1, NULL);
	expect(undef_get(268, 1, 0xff80 | 0x0001, &am, &opt, &exec) == OMCI_MR_ATTR_FAILED && am == 0 && opt == 0x0001 &&
	       exec == 0x0500, "mode undefined attr: no persona, 268 attrs 1-9 + 16 -> 9, optional 0x0001, execution 0x0500");
	expect(undef_get(268, 1, 0xff80, &am, &opt, &exec) == OMCI_MR_ATTR_FAILED && am == 0 && opt == 0 && exec == 0x0500,
	       "mode undefined attr: 268 attrs 1-9 alone keep stock2's 9, execution 0x0500, optional 0");
	/*@ W1293 / W1296: the G-010G-R beside the undefined attribute: the mask names the attributes returned, packed (MecMgr's walk
	 * takes validSet only). W1342 (TASKS #782, W1306 A1): what the OLT is shown is the G-010G-R's class — 268's attributes 6
	 * and 8 are defined and readable there (libmib option 1), so they are returned too where stock2's prop 0x100 flagged them:
	 * mask 0xff80, the values in place, execution 0 */
	mfix(omcid_persona_find("g010g_r"));
	{
		struct me *g = mib_me_create(&M, 268, 1, NULL);
		if (g) {
			g->data[9] = 0x66;                         /* attribute 6, UNI counter (1 B @9) */
			g->data[10] = 0x07; g->data[11] = 0x77;    /* attribute 7, priority queue DS (2 B @10) */
		}
		expect(g && undef_get(268, 1, 0xff80 | 0x0001, &am, &opt, &exec) == OMCI_MR_ATTR_FAILED && am == 0xff80 &&
		       opt == 0x0001 && exec == 0 && g_r.content[3 + 9] == 0x66 && g_r.content[3 + 10] == 0x07 &&
		       g_r.content[3 + 11] == 0x77,
		       "mode undefined attr: the G-010G-R, 268 attrs 1-9 + 16 -> 9, mask 0xff80 (6 / 8 shown: its class has them), "
		       "optional 0x0001, execution 0");
	}
	/* the promiscuous FGW6: the undefined attribute is dropped before the class answers (omcid_persona_get_mask) */
	mfix(omcid_persona_find("fgw6"));
	expect(undef_get(256, 0, 0x8001, &am, &opt, &exec) == OMCI_MR_OK && am == 0x8000 && opt == 0 && exec == 0,
	       "mode undefined attr: the FGW6 (promiscuous) -> 0 with attribute 1 alone");
	omcid_test_stack_set(NULL);
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_mode_get_undef);

/*@ ------------------------------------------------------------------------------------------------ TASKS #691 (W1284) */
/*@ ME 278 attribute 3 (Policy) on the Broadcom family: the FGW6's class table marks only attribute 2 read-only (W1065). The fgw6
 * device states it as its own (model evidence): the Set is stored and read back, where its promiscuous rule alone answered 0 and
 * kept nothing. The broadcom family holds the same fact as provisional (one image). A PTIN serial without a device has NO family
 * since W1414 (part I3: three software stacks under that code): omcid's own read-only answer (9), and the owner's +family.classes
 * row has no family to apply */
static void t_mode_broadcom_278(void)
{
	u8 c[32];
	struct me *ts;
	const struct omcid_persona *fgw6 = omcid_persona_find("fgw6"), *bcm = omcid_persona_family_named("broadcom");
	expect(fgw6 && bcm && omcid_persona_family_of("PTIN") == NULL,
	       "mode broadcom 278: the library has the fgw6 device and the broadcom family; PTIN names no family");
	if (!fgw6 || !bcm)
		return;
	mfix(fgw6);
	omcid_test_stack_set(bcm);
	ts = mib_me_create(&M, 278, 0xff00, NULL);
	expect(ts != NULL, "mode broadcom 278: fixture scheduler 0xff00");
	if (!ts)
		return;
	ts->data[4] = 1;
	memset(c, 0, sizeof c);
	c[0] = 0x20; c[2] = 2;
	expect(msend(OMCI_ACT_SET, 278, 0xff00, c, 3) == OMCI_MR_OK && ts->data[4] == 2,
	       "mode broadcom 278: fgw6 — Set 278 0xff00 Policy 2 -> 0, stored (the FGW6's table: only attribute 2 read-only)");
	expect(get1(278, 0xff00, 0x2000) == OMCI_MR_OK && g_r.content[3] == 2, "mode broadcom 278: fgw6 — Get 278 Policy reads 2 back");
	c[0] = 0x40; c[1] = 0x00; c[2] = 0x80; c[3] = 0x01;
	expect(msend(OMCI_ACT_SET, 278, 0xff00, c, 4) == OMCI_MR_OK && get_be16(ts->data + 2) == 0,
	       "mode broadcom 278: fgw6 — attribute 2 stays read-only (promiscuous 0, nothing kept)");
	/* a PTIN serial no device matches: no family — omcid's own answer */ /*@ W1414 */
	mfix(NULL);
	omcid_test_stack_set(omcid_persona_family_of("PTIN"));
	ts = mib_me_create(&M, 278, 0xff00, NULL);
	memset(c, 0, sizeof c);
	c[0] = 0x20; c[2] = 2;
	expect(ts && msend(OMCI_ACT_SET, 278, 0xff00, c, 3) == OMCI_MR_ATTR_FAILED && ts->data[4] == 0,
	       "mode broadcom 278: a PTIN serial, no device — no family: omcid's own answer, Policy read-only (9, not stored)");
	omcid_test_rows_set(OMNG_PROW_SWITCH, "+family.classes");
	expect(ts && msend(OMCI_ACT_SET, 278, 0xff00, c, 3) == OMCI_MR_ATTR_FAILED && ts->data[4] == 0,
	       "mode broadcom 278: a PTIN serial, no device — the owner's +family.classes has no family to apply: 9, not stored");
	omcid_test_rows_set(OMNG_PROW_SWITCH, NULL);
	omcid_test_stack_set(NULL);
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_mode_broadcom_278);

/*@ ------------------------------------------------------------------------------------------------ W1164 (TASKS #745) */
/* a Set of one 1-byte attribute of ONU-G (the OLT's frame); the answer's result */
static u8 onug_set(u16 mask, u8 v)
{
	u8 c[3];
	set_be16(c, mask);
	c[2] = v;
	return msend(OMCI_ACT_SET, 256, 0, c, 3);
}

/*@ W1344: the OLT changes to vendor v — this session's OLT-G row, the OLT-G update's call (the kept record stored when a persona
 * in force states modes), then a MIB build (it fixes every mode on the record) */
static void mode_olt(const u8 v[4])
{
	omcid_test_olt_row(&M, (const char *)v, NULL);
	omcid_olt_set(&M);
	mib_reset(&M);
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	(void)mib_me_create(&M, 11, 0x0101, NULL);   /* (mfix's PPTP, gone with the rebuild) */
}

/*@ the Huawei ONU-G (the library's huawei stack, classes 256; hw_issue119's two OPEN rows): attribute 4 RW — stored, read back, and the
 * traffic management the module RUNS unchanged (OMCID-FIX(tm mode own)); the values its Set refuses (`refuse`): attribute 4 or 6
 * above 1 -> 3, attribute 6 = 1 -> 9 while the OLT is not another maker's — nothing carried out, the OEM's answer kept by the
 * default policy, the owner's record "oem_refuses"; omcid's own answers with no stack and on the CLI */
static void t_mode_huawei_onug(void)
{
	static const u8 hwtc[4] = { 'H', 'W', 'T', 'C' }, alcl[4] = { 'A', 'L', 'C', 'L' };
	u8 tm0, why = 0;
	mfix(NULL);
	tm0 = omcid_traffic_management_opt(&C);
	expect(onug_set(0x1000, 0) == OMCI_MR_ATTR_FAILED && onug_set(0x0400, 1) == OMCI_MR_OK,
	       "mode huawei onu-g: no stack -> omcid's own (attribute 4 read-only 9, battery backup 1 taken)");
	mfix(NULL);
	omcid_test_stack_set(omcid_persona_family_of("HWTC"));
	expect(onug_set(0x1000, 0) == OMCI_MR_OK && get1(256, 0, 0x1000) == OMCI_MR_OK && g_r.content[3] == 0,
	       "mode huawei onu-g: a Set of attribute 4 (RW in every Huawei HGU) -> 0, read back");
	expect(omcid_traffic_management_opt(&C) == tm0 && omcid_onu_g_traff_mgmt_latched() == tm0 &&
	       omcid_equip_api_traff_mgmt_opt() == tm0,
	       "mode huawei onu-g: the traffic management the module runs is unchanged by the OLT's write (stored only)");
	expect(onug_set(0x1000, 2) == OMCI_MR_PARAM_ERR && get1(256, 0, 0x1000) == OMCI_MR_OK && g_r.content[3] == 0,
	       "mode huawei onu-g: attribute 4 = 2 -> 3 (R020 fcn_563e0 'Para error!'), nothing written");
	expect(onug_set(0x0400, 1) == OMCI_MR_ATTR_FAILED && get_be16(g_r.content + 1) == 0 && get_be16(g_r.content + 3) == 0 &&
	       get1(256, 0, 0x0400) == OMCI_MR_OK && g_r.content[3] == 0,
	       "mode huawei onu-g: battery backup 1, the OLT not identified -> 9 with every mask 0 (fcn_56530), nothing written");
	{
		struct omcid_asked_obs o;
		memset(&o, 0, sizeof o);
		o.cls = 256;
		o.action = OMCI_ACT_SET;
		o.own = o.result = OMCI_MR_ATTR_FAILED;
		o.oem_value = true;
		expect(omcid_asked_classify(&o, &why) == OMCID_ASK_REFUSED && why == OMCID_WHY_OEM_REFUSES,
		       "mode huawei onu-g: the owner's record names it the stock ONT's refusal (oem_refuses)");
	}
	expect(onug_set(0x0400, 2) == OMCI_MR_PARAM_ERR && onug_set(0x0400, 0) == OMCI_MR_OK,
	       "mode huawei onu-g: battery backup 2 -> 3, 0 -> 0");
	/*@ W1344: the rule holds in the huawei engine's mode `huawei` (its OLT type: OMCI_PRO_IsThirdPartyOlt), decided on the OLT
	 * the module KEPT — a fresh start (no record) is Huawei, R020 OMCI_PRO_OltIdentifyInit. W1334 §5.4.1 (g): a family's list
	 * shapes no MIB and follows the record at once, as the HGU applies a new type at the Set */
	omcid_test_olt_row(&M, "    ", NULL);
	omcid_olt_set(&M);
	expect(onug_set(0x0400, 1) == OMCI_MR_ATTR_FAILED && !omcid_olt_kept()->known,
	       "mode huawei onu-g: battery backup 1, the OLT-G vendor id the template's four spaces (not identified, nothing kept) "
	       "-> 9");
	mode_olt(hwtc);
	expect(onug_set(0x0400, 1) == OMCI_MR_ATTR_FAILED, "mode huawei onu-g: battery backup 1 on a Huawei OLT (HWTC kept) -> 9");
	omcid_test_olt_row(&M, (const char *)alcl, NULL);
	omcid_olt_set(&M);
	expect(omcid_olt_kept()->known && !memcmp(omcid_olt_kept()->vendor, alcl, 4) && onug_set(0x0400, 1) == OMCI_MR_OK,
	       "mode huawei onu-g: a third party's OLT (ALCL) kept — the family's mode follows it at once (no MIB build): 0");
	mode_olt(alcl);
	expect(onug_set(0x0400, 1) == OMCI_MR_OK && get1(256, 0, 0x0400) == OMCI_MR_OK && g_r.content[3] == 1,
	       "mode huawei onu-g: battery backup 1 on a third party's OLT (ALCL, the next build) -> 0, stored and read back");
	expect(omcid_olt_stats()->reregs == 0, "mode huawei onu-g: a family's mode never re-registers (no MIB depends on it)");
	mode_olt(hwtc);
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_CLI);
	expect(onug_set(0x0400, 1) == OMCI_MR_OK, "mode huawei onu-g: the CLI keeps omcid's own answer (battery backup 1 taken)");
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	/* a value rule on a class the default policy would store (a PPTP's administrative state): the OEM's refusal is kept */
	{
		static const struct omcid_val_refusal vr = { 5, OMCI_MR_PARAM_ERR, 0, 1, 1 };
		static struct omcid_lib_class lc;
		static struct omcid_persona fs;
		u8 c[3];
		memset(&lc, 0, sizeof lc);
		lc.cls.class_id = 11;
		lc.refuse = &vr;
		lc.nrefuse = 1;
		lc.evidence = OMCID_PEV_MAKER;
		memset(&fs, 0, sizeof fs);
		fs.name = "w1164";
		fs.kind = OMCID_PK_FAMILY;
		fs.unsupported = OMCID_UNSUP_DEFAULT;
		fs.classes = &lc;
		fs.nclasses = 1;
		omcid_test_stack_set(&fs);
		set_be16(c, 0x0800);
		c[2] = 1;
		expect(msend(OMCI_ACT_SET, 11, 0x0101, c, 3) == OMCI_MR_PARAM_ERR && omcid_accept_kind(11, 0x0101, NULL) == 0,
		       "mode value rule: the stock ONT's refusal of a PPTP value -> its 3, nothing held (the default policy keeps it)");
		c[2] = 0;
		expect(msend(OMCI_ACT_SET, 11, 0x0101, c, 3) == OMCI_MR_OK, "mode value rule: a value no rule names -> carried out");
		/* a promiscuous device (the FGW6's rule: every failing Set answered 0) with the same rule: the OEM's refusal stands —
		 * the rule is its own stack's answer, no answer rule rewrites it */
		fs.kind = OMCID_PK_MODEL;
		fs.unsupported = OMCID_UNSUP_SUCCESS;
		fs.unsupported_set = true;   /*@ (the entry states its rule: the resolver reads no other, W1189 R3) */
		omcid_test_stack_set(NULL);
		omcid_test_persona_set(&fs);
		c[2] = 1;
		expect(omcid_persona_unsupported() == OMCID_UNSUP_SUCCESS && msend(OMCI_ACT_SET, 11, 0x0101, c, 3) == OMCI_MR_PARAM_ERR,
		       "mode value rule: under a promiscuous device the OEM's refusal of the value stands (3, not rewritten to 0)");
		omcid_test_persona_set(NULL);
	}
	omcid_olt_reset();
	omcid_test_stack_set(NULL);
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_mode_huawei_onug);

/*@ W1440 part HV: the stock ONT's refusal of a Set comes BEFORE the module's own "attribute not writable" — the household ONT7
 * answers 1 to the OLT's Set of ONU-G attribute 6, which its model shows read-only (W1417 §2.0 row 13). Here ONU-G attribute 4
 * (read-only in the module's class, no stack restating it) with a rule refusing every value with result 1: the rule's 1, nothing
 * written; a Set the rule does not name (attribute 6, writable) carried out; a read-only attribute no rule names (attribute 5)
 * still the module's 9; the CLI keeps omcid's own 9 */
static void t_mode_refuse_before_wr(void)
{
	static const struct omcid_val_refusal vr = { 4, OMCI_MR_PROC_ERR, 0, 0, 0xffffffffu };
	static struct omcid_lib_class lc;
	static struct omcid_persona fs;
	mfix(NULL);
	expect(onug_set(0x1000, 1) == OMCI_MR_ATTR_FAILED, "refuse before wr: control — no rule, ONU-G 4 read-only -> 9");
	memset(&lc, 0, sizeof lc);
	lc.cls.class_id = 256;
	lc.refuse = &vr;
	lc.nrefuse = 1;
	lc.evidence = OMCID_PEV_MAKER;
	memset(&fs, 0, sizeof fs);
	fs.name = "hv";
	fs.kind = OMCID_PK_FAMILY;
	fs.unsupported = OMCID_UNSUP_DEFAULT;
	fs.classes = &lc;
	fs.nclasses = 1;
	omcid_test_stack_set(&fs);
	expect(onug_set(0x1000, 0x55) == OMCI_MR_PROC_ERR && get_be16(g_r.content + 1) == 0 && get_be16(g_r.content + 3) == 0,
	       "refuse before wr: the stock ONT's refusal of a read-only attribute -> its 1, every mask 0 (not the module's 9)");
	expect(get1(256, 0, 0x1000) == OMCI_MR_OK && g_r.content[3] != 0x55, "refuse before wr: nothing written");
	expect(onug_set(0x0400, 0) == OMCI_MR_OK, "refuse before wr: a Set the rule does not name (attribute 6) -> carried out");
	expect(onug_set(0x0800, 1) == OMCI_MR_ATTR_FAILED,
	       "refuse before wr: a read-only attribute no rule names (attribute 5) -> the module's 9");
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_CLI);
	expect(onug_set(0x1000, 1) == OMCI_MR_ATTR_FAILED, "refuse before wr: the CLI keeps omcid's own answer (9)");
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	omcid_test_stack_set(NULL);
}
OMCID_UTEST(t_mode_refuse_before_wr);

/*@ ------------------------------------------------------------------------------------------------ TASKS #745 (W1163) */
/* an EXTENDED request (device id 0x0B, AR set, no MIC) through the dispatcher: the answer's content in g_r */
static u8 xsend(u8 action, u16 cls, u16 inst, const u8 *c, u16 n)
{
	u8 q[64];
	int len;
	set_be16(q, g_tci++);
	q[2] = (u8)(action | OMCI_MT_AR);
	q[3] = OMCI_DEV_EXTENDED;
	set_be16(q + 4, cls);
	set_be16(q + 6, inst);
	set_be16(q + 8, n);
	if (n)
		memcpy(q + 10, c, n);
	len = msg_handle(&C, &M, q, 10u + n, g_rsp, sizeof g_rsp);
	if (len <= 0 || omci_parse(g_rsp, (u32)len, &g_r) != 0)
		return 0xff;
	return g_r.content_len ? g_r.content[0] : 0xfe;
}

/* a Start / End software download answer as its handler builds it (omcid_me_swimage.c put_rsp: 3 / 2 bytes), shaped by the
 * table in force: its content length */
static u32 dl_shaped(u8 action)
{
	struct omci_msg m;
	struct omci_rsp r;
	memset(&m, 0, sizeof m);
	memset(&r, 0, sizeof r);
	m.action = action;
	m.extended = true;
	r.extended = true;
	r.content[0] = 0;
	r.content[1] = action == OMCI_ACT_SW_DL_START ? 4u : 0u;
	r.clen = action == OMCI_ACT_SW_DL_START ? 3u : 2u;
	omcid_persona_ext_shape(&m, &r);
	return r.clen;
}

/* the extended answers' content lengths — the table in force: under the Huawei stack its 11 HGU
 * stacks' (OMCI_PRO_SetOutMsgLength's table, OMCI_PRO_SetFailOutMsgLength) as a Huawei HGU answered a Huawei OLT (hw_issue119):
 * a Set 1 (5 when refused with 9), a Create 3 whatever its result, a Get 7 + its values, a refused Get 7, MIB upload 2, Start /
 * End download 6 / 5; under ma5671a_own (its own rule) stock2's: a refusal msg_handle makes itself (4 / 5 / 2 / 7) the result
 * alone, a Set 5; with no stack, and under a stack whose lengths are provisional (ALCL), G.988's: a Set 5, a refused Create 3, a
 * refused Get 7, Start / End download 3 / 2. A baseline answer is never shaped */ /*@ TASKS #745; W1163, W1164 */
static void t_mode_ext_len(void)
{
	u8 c[8], base_hw[OMCI_FRAME_MAX], base_none[OMCI_FRAME_MAX];
	for (int mode = 0; mode < 4; mode++) {
		bool hw = mode == 1, own = mode == 2;
		mfix(own ? omcid_persona_find("ma5671a_own") : NULL);
		if (mode == 1 || mode == 2)
			omcid_test_stack_set(omcid_persona_family_of("HWTC"));
		if (mode == 3)
			omcid_test_stack_set(omcid_persona_family_of("ALCL"));
		const char *who = mode == 0 ? "no stack: G.988" : mode == 1 ? "huawei" : mode == 2 ? "ma5671a_own + the Huawei stack" :
				  "the ALCL stack: G.988";
		char t[200];
		/* a Set the PPTP takes: attribute 5 (administrative state) 1 */
		set_be16(c, 0x0800);
		c[2] = 1;
		{
			u8 res = xsend(OMCI_ACT_SET, 11, 0x0101, c, 3);
			snprintf(t, sizeof t, "mode ext len (%s): a Set done -> content length %u (result %u, length %u)", who,
				 hw ? 1u : 5u, res, (unsigned)g_r.content_len);
			/* (under the strict ma5671a_own the fake driver's PPTP refuses it, 3: the length is the point here) */
			expect((res == OMCI_MR_OK || own) && g_r.content_len == (hw ? 1u : 5u), t);
		}
		/* a Set refused with 9 (ONU-G attribute 1, the vendor id: read-only in every stack): result + both masks in all */
		set_be16(c, 0x8000);
		memcpy(c + 2, "ABCD", 4);
		snprintf(t, sizeof t, "mode ext len (%s): a Set refused 9 -> content length 5", who);
		expect(xsend(OMCI_ACT_SET, 256, 0, c, 6) == OMCI_MR_ATTR_FAILED && g_r.content_len == 5u, t);
		/* a Create refused (ONU-G is the module's own: omcid's answer in every mode): result + execution mask, but under
		 * ma5671a_own the result alone (stock2's msg_handle) */
		set_be16(c, 0);
		snprintf(t, sizeof t, "mode ext len (%s): a Create refused -> content length %u", who, own ? 1u : 3u);
		expect(xsend(OMCI_ACT_CREATE, 256, 1, c, 2) != OMCI_MR_OK && g_r.content_len == (own ? 1u : 3u) &&
		       (own || (g_r.content[1] == 0 && g_r.content[2] == 0)), t);
		/* a Get: its 7 header bytes + the value (1 byte), in every mode */
		set_be16(c, 0x0800);
		{
			u8 res = xsend(OMCI_ACT_GET, 11, 0x0101, c, 2);
			snprintf(t, sizeof t, "mode ext len (%s): a Get keeps its values (7 + 1; result %u, length %u)", who, res,
				 (unsigned)g_r.content_len);
			expect(res == OMCI_MR_OK && g_r.content_len == 8u && (own || g_r.content[7] == 1), t);
		}
		/* a Get refused (an ONU-G instance the module lacks: 5) -> the header alone; stock2's the result alone */
		snprintf(t, sizeof t, "mode ext len (%s): a Get refused -> content length %u", who, own ? 1u : 7u);
		expect(xsend(OMCI_ACT_GET, 256, 9, c, 2) == OMCI_MR_UNKNOWN_ME_INST && g_r.content_len == (own ? 1u : 7u), t);
		/* Start / End software download: Huawei's 6 / 5, G.988's and stock2's 3 / 2 */ /*@ item 3, W1164 */
		snprintf(t, sizeof t, "mode ext len (%s): Start / End download -> content length %u / %u (%u / %u)", who,
			 hw ? 6u : 3u, hw ? 5u : 2u, (unsigned)dl_shaped(OMCI_ACT_SW_DL_START), (unsigned)dl_shaped(OMCI_ACT_SW_DL_END));
		expect(dl_shaped(OMCI_ACT_SW_DL_START) == (hw ? 6u : 3u) && dl_shaped(OMCI_ACT_SW_DL_END) == (hw ? 5u : 2u), t);
		/* MIB upload: the command count (2 bytes) in every mode */
		snprintf(t, sizeof t, "mode ext len (%s): MIB upload -> content length 2", who);
		expect(xsend(OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0) != 0xff && g_r.content_len == 2u, t);
		/*@ W1162 x W1163 (W1189: the owner's gpon.onu.persona_answer row): a fixed answer keeps the frame the profile builds —
		 * the result is the row's, the extended length the table's (Huawei's and G.988's: a Get's 7 header bytes;
		 * ma5671a_own names no Get 6: the result alone, as built) */
		{
			omcid_test_rows_set(OMNG_PROW_ANSWER, "11.get=6");
			set_be16(c, 0x0800);
			u8 res = xsend(OMCI_ACT_GET, 11, 0x0101, c, 2);
			snprintf(t, sizeof t, "mode ext len (%s): an owner's answer row 6 to a Get -> content length %u (result %u, length "
				 "%u)", who, own ? 1u : 7u, res, (unsigned)g_r.content_len);
			expect(res == 6 && g_r.content_len == (own ? 1u : 7u), t);
			omcid_test_rows_set(OMNG_PROW_ANSWER, NULL);
		}
		/* a baseline Set's answer is the same frame whatever the stack */
		set_be16(c, 0x0800);
		c[2] = 0;
		if (mode == 0 || mode == 1) {
			struct omci_msg br;
			int rc = xfer(&C, &M, 0x7700, OMCI_ACT_SET, 11, 0x0101, c, 3, mode ? base_hw : base_none, &br);
			expect(rc == 0 && br.content[0] == OMCI_MR_OK, "mode ext len: a baseline Set done");
		}
		omcid_test_stack_set(NULL);
		omcid_test_persona_set(NULL);
	}
	expect(!memcmp(base_hw, base_none, OMCI_BASELINE_LEN), "mode ext len: a baseline answer is unchanged by the Huawei stack");
}
OMCID_UTEST(t_mode_ext_len);
