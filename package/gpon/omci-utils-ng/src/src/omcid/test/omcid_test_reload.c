/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_reload.c — TASKS #620: the in-process reload of OUR omcid (omcid_reload.c). The plan per key (each effect
 * class of DESIGN_NATIVE_CONFIG §3.1 that omcid owns), the re-registration's driver sequence and its failure arms, the
 * credentials inside the line-off window (W762's cases, moved from config_onu's ident_test `live_*`), the teardown and the
 * build in a process restart's order, and THE ORDER RULE: no LAN-port call (enable, disable, a configuration clearing
 * uni_port_en) while the PON line is switched off — mod_onu refreshes a port's cached link status only with the line flag
 * set (W795), and an enable after a toggle with the line off left the host link's receive path dead (bench r654,
 * 2026-10-17) — over the fakes' log and over a REAL teardown + build of a PPTP template (t_rereg_lan_order). A recording
 * driver stands in for /dev/onu0 (its line, serial, password, PLOAM state and LAN port). The daemon's glue (ubus, SIGHUP,
 * the document, the start cycle) is the qemu suites' (hooktest/crash_inproc.py, tools/omcid_exec_diff/omcid_exec_diff.py
 * --reload). */
#include "omcid_test.h"
#include "str/str.h"
#include "io/io.h"
#include <string.h>
#include <errno.h>
#include "omcid_config.h"
#include "omcid_reload.h"
#include "omcid_equip.h"   /* OMCID_ENV_ABSENT */
#include "omcid_swimage.h" /* OMCID_SWDL_* */
#include "omcid_mcc.h"     /* omci_mcc_init / omci_mcc_reset: the multicast core's start-up step */
#include "omcid_mcast.h"   /* OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_SET */
#include "omcid_uni.h"     /* OMCID_IOC_LAN_PORT_*: the LAN port ME 11 switches */
#if !defined(__mips__)
#include <stdio.h>
#endif
#include "../config_onu/co_pure.h"
#include "../common/omng_line.h"   /* the leave's Dying_Gasp requests */ /*@ TASKS #688 */
#include "omcid_persona.h"         /* the running persona decides it */ /*@ TASKS #688 */
#include "omcid_library.h"         /* a changed persona library re-registers */ /*@ W1091 */

struct kv { const char *k, *v; };
struct tio { const struct kv *uci, *env; };

static long t_uci(void *user, const char *path, char *out, u32 cap)
{
	const struct tio *t = (const struct tio *)user;
	for (const struct kv *p = t->uci; p && p->k; p++)
		if (str_eq(p->k, path))
			return (long)strlcpy(out, p->v, cap);
	return -1;
}

static int t_env(void *user, const char *name, char *out, u32 cap)
{
	const struct tio *t = (const struct tio *)user;
	for (const struct kv *p = t->env; p && p->k; p++)
		if (str_eq(p->k, name)) {
			strlcpy(out, p->v, cap);
			return 0;
		}
	return OMCID_ENV_ABSENT;
}

static bool t_file(void *user, const char *path) { (void)user; (void)path; return false; }

/* a resolve + the parse the daemon does on it (opts_from: the resolved words, no real argv) */
static void conf(struct omcid_cfg *c, struct omcid_opts *o, const struct kv *uci, const struct kv *env)
{
	static struct tio t;
	static char *av[OMCID_CFG_ARGV_MAX + 2];
	struct omcid_cfg_io io = { &t, t_uci, t_env, t_file, NULL, 0 };   /*@ no netifd (W1035) */
	int n = 0;
	t.uci = uci;
	t.env = env;
	omcid_cfg_resolve(c, 0, &io);
	av[n++] = (char *)"omcid";
	for (int i = 0; i < c->argc; i++)
		av[n++] = (char *)c->argv[i];
	(void)omcid_opts_parse(o, n, av, NULL);
}

static struct omcid_cfg A, B;
static struct omcid_opts AO, BO;
static struct omcid_rl_plan P;

/* the plan between two configurations: the reasons as "a, b", the live keys likewise */
static const char *plan(const struct kv *ua, const struct kv *ea, const struct kv *ub, const struct kv *eb)
{
	static char r[256];
	conf(&A, &AO, ua, ea);
	conf(&B, &BO, ub, eb);
	omcid_rl_plan(&P, &A, &AO, &B, &BO);
	omcid_rl_reasons(&P, r, sizeof r);
	return r;
}

static void t_rl_plan(void)
{
	static const struct kv none[] = { { NULL, NULL } };
	static const struct kv veip[] = { { "gpon.onu.uni_type", "veip" }, { NULL, NULL } };
	static const struct kv mib_pptp[] = { { "gpon.onu.mib_file", "alu_data_1g_8q.ini" }, { NULL, NULL } };
	static const struct kv mib_veip[] = { { "gpon.onu.mib_file", "alu_data_1g_8q.ini" }, { "gpon.onu.uni_type", "veip" },
					      { NULL, NULL } };
	static const struct kv slot2[] = { { "gpon.onu.pon_slot", "2" }, { NULL, NULL } };
	static const struct kv slot14[] = { { "gpon.onu.pon_slot", "14" }, { NULL, NULL } };
	static const struct kv slot014[] = { { "gpon.onu.pon_slot", "0x0e" }, { NULL, NULL } };
	static const struct kv vend[] = { { "gpon.onu.vendor_id", "TEST" }, { NULL, NULL } };
	static const struct kv ver[] = { { "gpon.onu.ont_version", "CC4.A" }, { NULL, NULL } };
	static const struct kv ver0[] = { { "gpon.onu.ont_version", "CC4.A\\0\\0" }, { NULL, NULL } };
	static const struct kv omcc[] = { { "gpon.onu.omcc_version", "163" }, { NULL, NULL } };
	static const struct kv iop[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "iop_mask=16" }, { NULL, NULL } };
	static const struct kv iopenv[] = { { "omci_iop_mask", "16" }, { NULL, NULL } };
	static const struct kv lct0[] = { { "network.lct.device", "lct0" }, { NULL, NULL } };
	static const struct kv lct1[] = { { "network.lct.device", "lct1" }, { NULL, NULL } };
	static const struct kv lvl1[] = { { "gpon.onu.omci_log_level", "1" }, { NULL, NULL } };
	static const struct kv lvl7[] = { { "gpon.onu.omci_log_level", "7" }, { NULL, NULL } };
	static const struct kv lvl42[] = { { "gpon.onu.omci_log_level", "42" }, { NULL, NULL } };
	static const struct kv lvlabc[] = { { "gpon.onu.omci_log_level", "abc" }, { NULL, NULL } };
	static const struct kv con[] = { { "gpon.onu.omci_log_to_console", "1" }, { NULL, NULL } };
	static const struct kv tm1[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.cell", "256.4=1" },
					 { NULL, NULL } };
	static const struct kv tmold[] = { { "gpon.onu.tm_option", "1" }, { NULL, NULL } };
	static const struct kv tm1bad[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.cell", "256.4=1 257.3=x" },
					    { NULL, NULL } };
	/* the cells only a custom profile states beside the TM option — ONU2-G's product code,
	 * ME 7's flags and cells — compared by effect too */ /*@ W1334 §5.6 (part O2, the second coder) */
	static const struct kv pc1[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.cell", "257.3=340" },
					 { NULL, NULL } };
	static const struct kv me7c[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.cell", "7.1.3=1" },
					  { NULL, NULL } };
	static const struct kv me7p[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" },
					  { "gpon.u_t.cell", "7.0.5=CXC\\x20173" }, { NULL, NULL } };
	static const struct kv pad[] = { { "gpon.onu.ident_pad", "space" }, { NULL, NULL } };
	static const struct kv padv[] = { { "gpon.onu.ident_pad", "space" }, { "gpon.onu.ont_version", "V1" }, { NULL, NULL } };
	static const struct kv nopadv[] = { { "gpon.onu.ont_version", "V1" }, { NULL, NULL } };
	static const struct kv me6all[] = { { "gpon.onu.ont_version", "V1" },
					    { "gpon.onu.vendor_id", "ALCL" }, { "gpon.onu.equipment_id", "G-010S-P" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "card_identity=all" }, { NULL, NULL } };
	static const struct kv me6ver[] = { { "gpon.onu.ont_version", "V1" },
					    { "gpon.onu.vendor_id", "ALCL" }, { "gpon.onu.equipment_id", "G-010S-P" }, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "card_identity=1" }, { NULL, NULL } };
	static const struct kv vendsp[] = { { "gpon.onu.vendor_id", " TEST " }, { NULL, NULL } };
	static const struct kv oldf[] = { { "gpon.onu.vendor_id", "TEST" }, { "gpon.onu.mib_customized", "1" }, { NULL, NULL } };
	/* a typed software version applies — the on / off option that gated it is gone */ /*@ W1189 (R3) */
	static const struct kv sw1[] = { { "gpon.onu.omcid_version", "V1" }, { NULL, NULL } };
	static const struct kv sw2[] = { { "gpon.onu.omcid_version", "V2" }, { NULL, NULL } };
	static const struct kv swnul1[] = { { "gpon.onu.omcid_version", "\\0V1" }, { NULL, NULL } };
	static const struct kv swnul2[] = { { "gpon.onu.omcid_version", "\\0V2" }, { NULL, NULL } };
	static const struct kv sw2a[] = { { "gpon.onu.omcid_version", "V1" }, { "gpon.onu.omcid_version2", "W1" }, { NULL, NULL } };
	static const struct kv sw2b[] = { { "gpon.onu.omcid_version", "V1" }, { "gpon.onu.omcid_version2", "W2" }, { NULL, NULL } };
	static const struct kv iopm1[] = { { "gpon.onu.iopmask", "1" }, { NULL, NULL } };
	static const struct kv iopm0[] = { { "gpon.onu.iopmask", "0" }, { NULL, NULL } };
	static const struct kv refuse[] = { { "gpon.onu.olt_fw_download", "refuse" }, { NULL, NULL } };
	static const struct kv fsd[] = { { "gpon.onu.failsafe_delay", "30" }, { NULL, NULL } };
	static const struct kv loid[] = { { "gpon.onu.omci_loid", "SYNTLOID01" }, { NULL, NULL } };

	expect(str_eq(plan(none, none, none, none), "-") && !P.nlive && !P.nref && P.dbg_level == -1, "rl: nothing changed");
	expect(str_eq(plan(none, none, veip, none), "uni_type"), "rl: uni_type pptp -> veip moves the auto template");
	expect(str_eq(plan(mib_pptp, none, mib_veip, none), "-"), "rl: uni_type under an explicit mib_file moves nothing");
	expect(str_eq(plan(none, none, mib_pptp, none), "mib_file"), "rl: mib_file");
	expect(str_eq(plan(none, none, slot2, none), "pon_slot"), "rl: pon_slot set");
	expect(str_eq(plan(slot14, none, slot014, none), "-"), "rl: pon_slot 14 -> 0x0e is the same slot (014 would be octal 12, as omcid.sh read it)");
	/* ip_hosts by effect — 1, unset and an ignored text add nothing, so between them nothing moves */ /*@ W866 (TASKS #633 MT1) */
	{
		static const struct kv ih3[] = { { "gpon.onu.ip_hosts", "3" }, { NULL, NULL } };
		static const struct kv ih03[] = { { "gpon.onu.ip_hosts", "03" }, { NULL, NULL } };
		static const struct kv ih1[] = { { "gpon.onu.ip_hosts", "1" }, { NULL, NULL } };
		static const struct kv ihbad[] = { { "gpon.onu.ip_hosts", "99" }, { NULL, NULL } };
		expect(str_eq(plan(none, none, ih3, none), "ip_hosts") && str_eq(plan(ih3, none, ih1, none), "ip_hosts"),
		       "rl: ip_hosts 2..10 set / back to 1 -> re-register");
		expect(str_eq(plan(none, none, ih1, none), "-") && str_eq(plan(ih1, none, ihbad, none), "-") &&
		       str_eq(plan(ih3, none, ih03, none), "-"), "rl: ip_hosts unset -> 1 -> an ignored value / 3 -> 03: no effect, nothing");
	}
	expect(str_eq(plan(none, none, vend, none), "vendor_id"), "rl: vendor_id (the identity transform)");
	expect(str_eq(plan(ver, none, ver0, none), "-"), "rl: CC4.A vs CC4.A\\0\\0 decode to the same bytes");
	expect(str_eq(plan(none, none, omcc, none), "omcc_version"), "rl: omcc_version");
	expect(str_eq(plan(none, none, iop, none), "policy"), "rl: the custom profile's item iop_mask (named by its list, policy)");
	expect(str_eq(plan(none, none, none, iopenv), "-") && str_eq(plan(iop, none, iop, iopenv), "-"),
	       "rl: the U-Boot variable omci_iop_mask is not read (W1189): nothing moves");
	expect(str_eq(plan(lct0, none, lct1, none), "network.lct.device"), "rl: the LCT port");
	expect(str_eq(plan(none, none, lvl1, none), "-") && P.nlive == 1 && str_eq(P.live[0], "omci_log_level") &&
	       P.dbg_level == 1, "rl: omci_log_level 3 -> 1 is LIVE");
	expect(str_eq(plan(none, none, lvl7, none), "-") && P.nlive == 0 && P.nref == 1 &&
	       str_eq(P.ref[0].key, "omci_log_level") && P.dbg_level == -1 && strstr(P.ref[0].why, "it is not a level 0-4") &&
	       !strstr(P.ref[0].why, "'7'") && strstr(P.ref[0].why, "uses level 3"), "rl: a stored level 7 is REFUSED (0..4), the default 3 already runs");
	/*@ W855: ONE range — 42 and "abc" are refused like 7 (until W855 42 read as "applied" and "abc" said nothing); from level
	 * 1 the default 3 is put in force WITH the refusal; the same refused text again says nothing new */
	expect(str_eq(plan(none, none, lvl42, none), "-") && P.nlive == 0 && P.nref == 1 && str_eq(P.ref[0].key, "omci_log_level")
	       && strstr(P.ref[0].why, "it is not a level 0-4") && !strstr(P.ref[0].why, "42"),
	       "rl: a stored 42 is REFUSED, named (never quoted)");
	expect(str_eq(plan(none, none, lvlabc, none), "-") && P.nref == 1 &&
	       strstr(P.ref[0].why, "it is not a level") && !strstr(P.ref[0].why, "abc"),
	       "rl: a stored 'abc' is REFUSED, named");
	expect(str_eq(plan(lvl1, none, lvl42, none), "-") && P.nlive == 0 && P.nref == 1 && P.dbg_level == 3,
	       "rl: level 1 -> 42: refused, the default 3 put in force");
	expect(str_eq(plan(lvl42, none, lvl42, none), "-") && P.nlive == 0 && P.nref == 0 && P.dbg_level == -1,
	       "rl: the same refused text again: nothing to say");
	expect(str_eq(plan(lvl42, none, lvlabc, none), "-") && P.nref == 1, "rl: another refused text is said again");
	/*@ W1036: an omcc_version the registry refuses (and, W1334 §5.6 part O3, an iop_mask item the profile's grammar refuses) is
	 * answered as refused, naming what runs instead; the default then running is a change of the running value like any other
	 * (163 -> 160: re-registers) */
	{
		static const struct kv omccbad[] = { { "gpon.onu.omcc_version", "abc" }, { NULL, NULL } };
		static const struct kv iopbad[] = { { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }, { "gpon.u_t.policy", "iop_mask=0x1g" }, { NULL, NULL } };
		expect(str_eq(plan(none, none, omccbad, none), "-") && P.nref == 1 && str_eq(P.ref[0].key, "omcc_version") &&
		       strstr(P.ref[0].why, "it is not an OMCC version") && !strstr(P.ref[0].why, "abc") && strstr(P.ref[0].why, "as if empty") &&
		       strstr(P.ref[0].why, "130 (0x82)"),
		       "rl: a refused omcc_version is named; 160 already runs: nothing to re-register (W1036)");
		expect(str_eq(plan(omcc, none, omccbad, none), "omcc_version") && P.nref == 1,
		       "rl: 163 -> a refused text: refused AND re-registered with 160 (W1036)");
		expect(str_eq(plan(omccbad, none, omccbad, none), "-") && P.nref == 0, "rl: the same refused omcc text: said once");
		expect(str_eq(plan(none, none, iopbad, none), "-") && P.nref == 1 && str_eq(P.ref[0].key, "policy") &&
		       strstr(P.ref[0].why, "1 of its rows is refused"),
		       "rl: a refused iop_mask item is named (W1036; its list, the custom profile's policy)");
		expect(str_eq(plan(iop, none, iopbad, none), "policy") && P.nref == 1,
		       "rl: 16 -> a refused item: refused AND re-registered with 0 (W1036)");
	}
	expect(str_eq(plan(none, none, con, none), "-") && P.log_reopen && P.nlive == 1, "rl: omci_log_to_console is LIVE");
	expect(str_eq(plan(none, none, tm1, none), "cell"), "rl: the custom profile's cell 256.4 (the presented ONU-G attr 4)");
	expect(str_eq(plan(none, none, tmold, none), "-"), "rl: gpon.onu.tm_option is read no more (W1334 §5.6): nothing moves");
	expect(str_eq(plan(none, none, pc1, none), "cell") && str_eq(plan(pc1, none, none, none), "cell"),
	       "rl: the custom profile's cell 257.3 (the presented ONU2-G attr 3) comes and goes: re-registered, named");
	expect(str_eq(plan(none, none, me7c, none), "cell") && str_eq(plan(none, none, me7p, none), "cell") &&
	       str_eq(plan(me7c, none, me7c, none), "-"),
	       "rl: the custom profile's ME 7 flag (7.1.3) or product code (7.0.5) — what ME 7 starts with — re-registers, named; "
	       "the same cells nothing");
	expect(str_eq(plan(tm1, none, tm1bad, none), "-") && P.nref == 1 && str_eq(P.ref[0].key, "cell") &&
	       strstr(P.ref[0].why, "1 of its items is refused"),
	       "rl: a refused item of the custom profile's cells presents nothing new — answered as refused, named, nothing re-registers");
	/* the identity compared BY EFFECT (omcid_reload.c ident_plan) */ /*@ TASKS #621 */
	expect(str_eq(plan(none, none, pad, none), "-"), "rl: ident_pad with no identity text moves nothing");
	expect(str_eq(plan(nopadv, none, padv, none), "-"), "rl: gpon.onu.ident_pad is read no more (W1334 §5.6): over a set version too");
	expect(str_eq(plan(me6ver, none, me6all, none), "policy"), "rl: card_identity 1 -> all (ME 6 attrs 5 / 9: the custom "
	       "profile's item, named policy)");
	expect(str_eq(plan(vend, none, vendsp, none), "-"), "rl: ' TEST ' is TEST once trimmed (config_onu's read)");
	expect(str_eq(plan(vend, none, oldf, none), "-"),
	       "rl: mib_customized moves nothing (#658 D2: no old format, the vendor id stays the configured one)");
	expect(str_eq(plan(sw1, none, sw2, none), "omcid_version") && str_eq(plan(none, none, sw1, none), "omcid_version"),
	       "rl: omcid_version (a typed version applies)");
	expect(str_eq(plan(swnul1, none, swnul2, none), "-"), "rl: an omcid_version that decodes to nothing is not sent");
	expect(str_eq(plan(sw1, none, none, none), "omcid_version"), "rl: the software version removed");
	expect(str_eq(plan(sw2a, none, sw2b, none), "omcid_version2"), "rl: omcid_version2 (D34)");
	/* gpon.onu.iopmask (the VLAN recipes' switch) is retired with the recipes — omcid reads it no more */ /*@ TASKS #672 (W975) */
	expect(str_eq(plan(iopm1, none, iopm0, none), "-") && !P.nlive, "rl: iopmask 1 -> 0 moves nothing (retired with the recipes)");
	/* the local intent is LIVE — no re-registration, the key named applied at once */ /*@ TASKS #672 (W970 §1.3 (2)) */
	{
		static const struct kv uv1[] = { { "gpon.onu.uvlan", "100" }, { NULL, NULL } };
		static const struct kv uv2[] = { { "gpon.onu.uvlan", "200" }, { "gpon.onu.tvlan", "10:20" },
						 { "gpon.onu.mgmt_vlan", "4000" }, { NULL, NULL } };
		expect(str_eq(plan(uv1, none, uv2, none), "-") && P.nlive == 3 && str_eq(P.live[0], "uvlan") &&
		       str_eq(P.live[1], "tvlan") && str_eq(P.live[2], "mgmt_vlan"),
		       "rl: uvlan / tvlan / mgmt_vlan are LIVE (no re-registration, each named)");
		expect(str_eq(plan(uv1, none, uv1, none), "-") && !P.nlive, "rl: an unchanged uvlan is not named");
	}
	expect(str_eq(plan(none, none, refuse, none), "olt_fw_download") && P.swdl && P.swdl_mode == OMCID_SWDL_REFUSE,
	       "rl: olt_fw_download");
	expect(str_eq(plan(none, none, fsd, none), "-") && !P.nlive, "rl: failsafe_delay is not omcid's (next boot)");
	/* power saving: LIVE by effect (the next Set of ME 336), never a re-registration; a new refused text is answered as refused */
	{
		static const struct kv pso[] = { { "gpon.onu.power_saving", "olt" }, { NULL, NULL } };
		static const struct kv psn[] = { { "gpon.onu.power_saving", "never" }, { NULL, NULL } };
		static const struct kv psb[] = { { "gpon.onu.power_saving", "sometimes" }, { NULL, NULL } };
		bool up, down;
		up = str_eq(plan(none, none, pso, none), "-") && P.nlive == 1 && str_eq(P.live[0], "power_saving") && !P.nref;
		down = str_eq(plan(pso, none, psn, none), "-") && P.nlive == 1 && str_eq(P.live[0], "power_saving") && !P.nref;
		expect(up && down, "rl: power_saving never -> olt -> never is LIVE, no re-registration");
		expect(str_eq(plan(none, none, psn, none), "-") && !P.nlive && !P.nref,
		       "rl: power_saving absent -> never moves nothing (the same default)");
		up = str_eq(plan(none, none, psb, none), "-") && !P.nlive && P.nref == 1 && str_eq(P.ref[0].key, "power_saving") &&
		     strstr(P.ref[0].why, "stays awake") != NULL;
		down = str_eq(plan(pso, none, psb, none), "-") && P.nlive == 1 && str_eq(P.live[0], "power_saving") && P.nref == 1;
		expect(up && down, "rl: power_saving a refused text is answered refused and runs never");
	}
	expect(str_eq(plan(none, none, loid, none), "-"), "rl: the LOID is not the pure plan's (omcid_main.c plan_loid compares what the build read, D37)");
	{
		static const struct kv many[] = { { "gpon.onu.uni_type", "veip" }, { "gpon.onu.omcc_version", "163" },
						  { "gpon.onu.pon_slot", "2" }, { "gpon.onu.vendor_id", "TEST" }, { NULL, NULL } };
		expect(str_eq(plan(none, none, many, none), "uni_type, pon_slot, vendor_id, omcc_version"),
		       "rl: several keys = ONE plan, named in table order");
		omcid_rl_add(&P, "uni_type");
		expect(P.n == 4, "rl: a reason is added once");
	}
}
OMCID_UTEST(t_rl_plan);

/*@ W1091 (TASKS #695): a changed persona library (W1189: a local profile installed) re-registers — the reload key `persona` —
 * and the same library (files unchanged) does not */
static long rl_local_read(void *user, const char *path, char *buf, u32 cap)
{
	static const char prof[] = "{\"format\": 4, \"device\": {\"name\": \"x_rl\", \"label\": \"a local profile\"}}";
	if (!str_eq(path, "RL/x_rl.json"))
		return omcid_test_lib_read(user, path, buf, cap);
	if (sizeof prof > cap)
		return -1;
	memcpy(buf, prof, sizeof prof);
	return (long)sizeof prof - 1;
}
static long rl_local_list(void *user, const char *dir, char *names, u32 cap)
{
	static const char one[] = "x_rl.json";
	(void)user;
	if (!str_eq(dir, "RL/") || sizeof one > cap)
		return -1;
	memcpy(names, one, sizeof one);
	return (long)sizeof one;
}

static void t_rl_plan_persona(void)
{
	static const struct kv none[] = { { NULL, NULL } };
	static const struct kv named[] = { { "gpon.onu.persona", "x_rl" }, { NULL, NULL } };
	const struct omcid_library *base = omcid_test_library(), *l, *again[2];
	char r[256];
	expect(strstr(plan(none, NULL, none, NULL), "persona") == NULL, "rl: the same persona library -> no persona key");
	l = omcid_test_lib_load(NULL, "RL/", rl_local_read, rl_local_list);   /* (THE loader: current until the next load) */
	omcid_test_lib_base();
	expect(l && l->loaded && l->ndev == base->ndev + 1, "rl: the library with a local profile loads");
	if (!l || !l->loaded) {
		omcid_test_lib_sweep();
		return;
	}
	/* the plan compares the RESOLVED profile, not the library — a local profile installed (or removed) that is not
	 * the base in force changes nothing the OLT sees: no re-registration (until C2 any library change re-registered) */ /*@ W1189 */
	conf(&A, &AO, none, NULL);
	again[0] = omcid_test_lib_load(NULL, "RL/", rl_local_read, rl_local_list);   /* the same files: the same library, current */
	conf(&B, &BO, none, NULL);
	omcid_test_lib_base();
	omcid_rl_plan(&P, &A, &AO, &B, &BO);
	omcid_rl_reasons(&P, r, sizeof r);
	expect(str_eq(r, "-") && A.lib == base && B.lib == l && again[0] == l && !P.nlive,
	       "rl: a local profile installed that is not in force -> nothing re-registers (the resolved profile is the same)");
	omcid_rl_plan(&P, &B, &BO, &A, &AO);
	omcid_rl_reasons(&P, r, sizeof r);
	expect(str_eq(r, "-"), "rl: ... and removed again: nothing either");
	/* ... the profile the owner names coming into the library: the base moves (it was refused, the identity chose) */
	conf(&A, &AO, named, NULL);
	again[1] = omcid_test_lib_load(NULL, "RL/", rl_local_read, rl_local_list);
	conf(&B, &BO, named, NULL);
	omcid_test_lib_base();
	omcid_rl_plan(&P, &A, &AO, &B, &BO);
	omcid_rl_reasons(&P, r, sizeof r);
	expect(A.prof.base_bad && !A.prof.base && B.prof.base && str_eq(B.prof.base->name, "x_rl") && str_eq(r, "-") &&
	       again[1] == l, "rl: the named local profile installed — one with no fact and no value of its own — resolves to the "
	       "same profile: nothing re-registers");
	omcid_test_lib_sweep();   /* (the configurations above are the test's) */
}
OMCID_UTEST(t_rl_plan_persona);

/* the owner's device (gpon.onu.persona) re-registers when the device IN FORCE moves — by effect, like the identity — and a
 * name the library does not have is answered as refused */ /*@ W1153 */
static void t_rl_plan_persona_owner(void)
{
	static const struct kv hw[] = { { "gpon.onu.vendor_id", "HWTC" }, { "gpon.onu.equipment_id", "HG8010H" }, { NULL, NULL } };
	static const struct kv hw_fgw6[] = { { "gpon.onu.vendor_id", "HWTC" }, { "gpon.onu.equipment_id", "HG8010H" },
					     { "gpon.onu.persona", "fgw6" }, { NULL, NULL } };
	static const struct kv hw_zte[] = { { "gpon.onu.vendor_id", "HWTC" }, { "gpon.onu.equipment_id", "HG8010H" },
					    { "gpon.onu.persona", "zte_f601" }, { NULL, NULL } };
	static const struct kv hw_bad[] = { { "gpon.onu.vendor_id", "HWTC" }, { "gpon.onu.equipment_id", "HG8010H" },
					    { "gpon.onu.persona", "no_such_device" }, { NULL, NULL } };
	static const struct kv pt[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" }, { NULL, NULL } };
	static const struct kv pt_fgw6[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" },
					     { "gpon.onu.persona", "fgw6" }, { NULL, NULL } };
	static const struct kv pt_auto[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" },
					     { "gpon.onu.persona", "auto" }, { NULL, NULL } };
	static const struct kv pt_gen[] = { { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" },
					    { "gpon.onu.persona", "generic" }, { NULL, NULL } };
	expect(strstr(plan(hw, NULL, hw_fgw6, NULL), "persona") != NULL, "rl: persona owner, auto (no device) -> fgw6 re-registers");
	expect(strstr(plan(hw_fgw6, NULL, hw_zte, NULL), "persona") != NULL, "rl: persona owner, fgw6 -> zte_f601 re-registers");
	expect(strstr(plan(hw_zte, NULL, hw, NULL), "persona") != NULL, "rl: persona owner, zte_f601 -> auto (none) re-registers");
	expect(str_eq(plan(pt, NULL, pt_fgw6, NULL), "-") && str_eq(plan(pt_fgw6, NULL, pt_auto, NULL), "-"),
	       "rl: persona owner, naming the device the identity already chooses re-registers nothing (by effect)");
	expect(strstr(plan(pt, NULL, pt_gen, NULL), "persona") != NULL && strstr(plan(pt_gen, NULL, pt, NULL), "persona") != NULL,
	       "rl: persona owner, generic over the identity's device (and back) re-registers");
	(void)plan(hw, NULL, hw_bad, NULL);
	expect(P.nref == 1 && str_eq(P.ref[0].key, "persona") && strstr(P.ref[0].why, "not a device of the persona library") &&
	       !strstr(P.ref[0].why, "no_such_device") && P.n == 0,
	       "rl: persona owner, a name the library lacks is refused (named), nothing re-registers (the identity still chooses)");
	(void)plan(hw_bad, NULL, hw_bad, NULL);
	expect(P.nref == 0, "rl: persona owner, the same refused name is not refused again");
}
OMCID_UTEST(t_rl_plan_persona_owner);

/* the options of the profile, by the RESOLVED profile's keys — the stack, the answer rule, a quirk, an
 * attribute, a class or a fact row that moves what the OLT reads re-registers and is named; the same row over a base that
 * already says so moves nothing; the owner's answer rows and the Dying Gasp rule are live; a text the profile refuses is
 * answered as refused and costs no other value */ /*@ W1189 (package C2) */
static bool live_is(const char *key)
{
	return P.nlive == 1 && str_eq(P.live[0], key);
}
static bool ref_is(const char *key, const char *part)
{
	return P.nref == 1 && str_eq(P.ref[0].key, key) && strstr(P.ref[0].why, part) != NULL;
}
/*@ THE CLASS ROWS' OWN LIBRARY (W1334 landing L4, W1431 §6): a class row's verdict depends on the class set the device in force
 * states, so the planner's two verdicts (a row that changes the set; a row that says what the set already says) are read on a
 * SYNTHETIC model, never on a shipped one — this pair ran on the ZTE F601's identity while that model stated no class set, and
 * inverted the day its table document landed (T21's sweep moved the tests that name a shipped model by name and left this one:
 * it names none, it reaches one by identity). rl_tab: an automatic model chosen by its identity, the module's template, the
 * synthetic library's synth_tables (classes 46, 79, 83, 171, 247, 253, 256, 262, 300, 654xx — no 336), its family stating
 * nothing; rl_other: another device of another family (the family follows the model); rl_omcc: a device presenting OMCC version
 * 163 while the module runs its own 160 (the presented version and the run apart). Read through rlx_read (RLX_PATH: this text,
 * laid out as format 4; the table document beside it on the disk: src/presets/test/compiled) */
#define RLX_PATH "src/presets/test/compiled/<the reload test's library>"
#define RLX_TMPL "src/presets/test/lib_rows/persona/"
static const char RLXLIB[] =
	"{'format': 4, 'devices': ["
	"{'name': 'rl_tab', 'label': 'RL tables', 'evidence': 'model', 'evidence_from': ['firmware'], "
	"'match': [{'vendor_id': 'RLTB', 'equipment_id_prefix': 'RL-TAB'}], 'family': 'rltab', 'uni_type': 'pptp', "
	"'oem_tables': {'id': 'synth_tables', 'sha256': '687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f'}, "
	"'cells': {'256.1': {'text': 'RLTB'}, '257.1': {'text': 'RL-TAB-1'}, '257.2': {'v': 160}}}, "
	"{'name': 'rl_other', 'label': 'RL other', 'evidence': 'model', 'evidence_from': ['firmware'], "
	"'match': [{'vendor_id': 'RLOT', 'equipment_id_prefix': 'RL-OTHER'}], 'family': 'rlot', 'uni_type': 'pptp', "
	"'cells': {'256.1': {'text': 'RLOT'}, '257.1': {'text': 'RL-OTHER-1'}, '257.2': {'v': 160}}}, "
	"{'name': 'rl_omcc', 'label': 'RL OMCC', 'evidence': 'model', 'evidence_from': ['firmware'], "
	"'match': [{'vendor_id': 'RLOC', 'equipment_id_prefix': 'RL-OMCC'}], 'family': 'rloc', 'uni_type': 'pptp', "
	"'cells': {'256.1': {'text': 'RLOC'}, '257.1': {'text': 'RL-OMCC-1'}, '257.2': {'v': 163}}}"
	"], 'families': ["
	"{'name': 'rltab', 'label': 'RL table family', 'maker': 'RL', 'software': 'rl tables'}, "
	"{'name': 'rlot', 'label': 'RL other family', 'maker': 'RL', 'software': 'rl other'}, "
	"{'name': 'rloc', 'label': 'RL OMCC family', 'maker': 'RL', 'software': 'rl omcc'}"
	"], 'oem_tables': [{'id': 'synth_tables', 'sha256': '687f8e938ef92faf585fe1d6273c65ab4ed6393b6704f63ecb32a0dc54cd952f', "
	"'label': 'Synthetic tables'}]}";
static long rlx_read(void *user, const char *path, char *buf, u32 cap)
{
	size_t n;
	if (!str_eq(path, RLX_PATH))
		return omcid_test_lib_read(user, path, buf, cap);
	n = strlen(RLXLIB);
	if (n >= cap)
		return -EFBIG;
	memcpy(buf, RLXLIB, n + 1);
	for (char *q = buf; *q; q++)
		if (*q == '\'')
			*q = '"';
	return omcid_test_fmt4(buf, cap);
}

static void t_rl_plan_profile(void)
{
	const struct omcid_library *rlx;
#define PT { "gpon.onu.vendor_id", "PTIN" }, { "gpon.onu.equipment_id", "GR141IG" }
#define ENDKV { NULL, NULL }
	static const struct kv pt[] = { PT, ENDKV };
	/* the owner's changes are the lists of a custom profile — its section over the same identity, empty */ /*@ W1334 §5.6 (part O3) */
#define PTU PT, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }
	static const struct kv ptu[] = { PTU, ENDKV };
	/* the synthetic library's (RLXLIB): rl_tab states a class set (synth_tables: 171 in it, 336 not) */
#define RT { "gpon.onu.vendor_id", "RLTB" }, { "gpon.onu.equipment_id", "RL-TAB" }
#define RO { "gpon.onu.vendor_id", "RLOT" }, { "gpon.onu.equipment_id", "RL-OTHER" }
#define RTU RT, { "gpon.onu.persona", "u_t" }, { "gpon.u_t", "profile" }
#define RC { "gpon.onu.vendor_id", "RLOC" }, { "gpon.onu.equipment_id", "RL-OMCC" }
	static const struct kv rt[] = { RT, ENDKV };
	static const struct kv ro[] = { RO, ENDKV };
	static const struct kv rc[] = { RC, ENDKV };
	static const struct kv rc163[] = { RC, { "gpon.onu.omcc_version", "163" }, ENDKV };
	static const struct kv rtu[] = { RTU, ENDKV };
	static const struct kv rt_cls[] = { RTU, { "gpon.u_t.class", "171=absent" }, ENDKV };
	static const struct kv rt_cls_same[] = { RTU, { "gpon.u_t.class", "336=absent" }, ENDKV };
	static const struct kv acc[] = { PTU, { "gpon.u_t.policy", "unsupported=refuse" }, ENDKV };
	static const struct kv acc_same[] = { PTU, { "gpon.u_t.policy", "unsupported=success" }, ENDKV };
	static const struct kv acc_bad[] = { PTU, { "gpon.u_t.policy", "unsupported=lenient" }, ENDKV };
	static const struct kv qrk[] = { PTU, { "gpon.u_t.policy", "unknown_class=4" }, ENDKV };
	static const struct kv qrk_same[] = { PTU, { "gpon.u_t.policy", "cp_type_any=on" }, ENDKV };
	static const struct kv qrk_off[] = { PTU, { "gpon.u_t.policy", "cp_type_any=off" }, ENDKV };
	static const struct kv qrk_bad[] = { PTU, { "gpon.u_t.policy", "no_such_quirk=on" }, ENDKV };
	static const struct kv qrk_mix[] = { PTU, { "gpon.u_t.policy", "no_such_quirk=on unknown_class=4" }, ENDKV };
	static const struct kv att[] = { PTU, { "gpon.u_t.attr", "256.2=absent" }, ENDKV };
	static const struct kv att_unk[] = { PTU, { "gpon.u_t.attr", "64999.2=absent" }, ENDKV };
	static const struct kv cls[] = { PTU, { "gpon.u_t.class", "336=absent" }, ENDKV };
	static const struct kv fct[] = { PTU, { "gpon.u_t.fact", "-model.policy" }, ENDKV };
	static const struct kv ans[] = { PTU, { "gpon.u_t.answer", "257.get=6" }, ENDKV };
	static const struct kv ans2[] = { PTU, { "gpon.u_t.answer", "257.get=6 65300.set.3=0" }, ENDKV };
	static const struct kv ans_bad[] = { PTU, { "gpon.u_t.answer", "257.poke=6" }, ENDKV };
	static const struct kv dg[] = { PTU, { "gpon.u_t.policy", "dying_gasp=off" }, ENDKV };
	static const struct kv dg_same[] = { PTU, { "gpon.u_t.policy", "dying_gasp=on" }, ENDKV };
	static const struct kv dg_bad[] = { PTU, { "gpon.u_t.policy", "dying_gasp=yes" }, ENDKV };
	/* the custom profile's label — the pages' name for it, read and shown (persona.base.profile) */ /*@ W1334 §5.6 (part O5a (4)) */
	static const struct kv lab[] = { PTU, { "gpon.u_t.label", "My profile" }, ENDKV };
	static const struct kv lab2[] = { PTU, { "gpon.u_t.label", "Another name" }, ENDKV };
	static const struct kv two[] = { PTU, { "gpon.u_t.answer", "257.get=6" }, { "gpon.u_t.policy", "unsupported=refuse unknown_class=4" }, ENDKV };
	/* the family: a LAYER under the model, never the owner's choice — it follows the model: another device by the
	 * identity brings its own family, and that re-registers as the device does (named persona) */ /*@ W1334 §5.5 */
	rlx = omcid_library_refresh(RLX_PATH, RLX_TMPL, NULL, rlx_read, NULL, NULL);   /* (THE loader: current until the next load) */
	expect(rlx && rlx->loaded, "rl: profile, the class rows' synthetic library loads");
	if (rlx && !rlx->loaded)
		SAY("  rl: the synthetic library: %s\n", rlx->error);
	/* (the two synthetic devices present one OMCC version, so the identity options come first and the persona after them —
	 * the shipped pair's 0xA2 / 0xA0 named the persona first, through the OMCC effect) */
	expect(str_eq(plan(rt, NULL, ro, NULL), "vendor_id, equipment_id, persona") && !P.nlive && !P.nref && A.prof.family_by == OMCID_FAM_MODEL &&
	       A.prof.family && str_eq(A.prof.family->name, "rltab") && B.prof.family_by == OMCID_FAM_MODEL && B.prof.family &&
	       str_eq(B.prof.family->name, "rlot"),
	       "rl: profile, another device by the identity brings its own family: re-registers, named persona (and the identity "
	       "options that chose it)");
	expect(str_eq(plan(rtu, NULL, rt_cls, NULL), "class") && !P.nref && str_eq(plan(rt_cls, NULL, rtu, NULL), "class"),
	       "rl: profile, a class row (the stock ONT lacks a class its model's set holds) re-registers, named class");
	expect(str_eq(plan(rtu, NULL, rt_cls_same, NULL), "-") && !P.nref,
	       "rl: profile, a class row that says what is already so (the model's set lacks the class) re-registers nothing");
	/*@ THE RUN apart from what the OLT reads (W1432 §4.2, omcid_config.c row_same): rl_omcc presents 163, the module runs its 160.
	 * The owner's omcc_version 163 leaves ONU2-G attribute 2 as it was and moves the version the module runs (omcid_omcc_set at
	 * the re-registration: the attribute layouts, the extended-message bit) — the line re-registers, named by the owner's option,
	 * and removing it again does the same. Each side's two versions are checked (the presented one: a layer's, else -1 = the
	 * run — the owner's option wins over the layers), so a case that moved the presented one too (and so passed through the
	 * presented version's own comparison) cannot pass here */
	{
		bool same_shown, ran;
		const char *r1 = plan(rc, NULL, rc163, NULL);
		bool ok1 = str_eq(r1, "omcc_version") && !P.nref && !P.nlive;
		same_shown = A.prof.base && str_eq(A.prof.base->name, "rl_omcc") && A.id.omcc == 163 &&
			     (B.id.omcc >= 0 ? (u32)B.id.omcc : B.prof.omcc_run) == 163u;
		ran = A.prof.omcc_run == 160u && B.prof.omcc_run == 163u;
		if (!same_shown || !ran)
			SAY("  rl: omcc run: BROKEN PROBE — device %s, presented %d then %d, run %u then %u\n",
			    A.prof.base ? A.prof.base->name : "none", A.id.omcc, B.id.omcc, (unsigned)A.prof.omcc_run,
			    (unsigned)B.prof.omcc_run);
		expect(ok1 && same_shown && ran && str_eq(plan(rc163, NULL, rc, NULL), "omcc_version") && !P.nref,
		       "rl: profile, the owner's OMCC version equal to the one the model presents: what the OLT reads stays, the "
		       "version the module runs moves — re-registers, named omcc_version (and back)");
		/* ... and through a model: another device presenting another version moves the presented one, never the run */
		ok1 = str_eq(plan(rt, NULL, rc, NULL), "vendor_id, equipment_id, persona") && !P.nref;
		expect(ok1 && A.id.omcc == 160 && B.id.omcc == 163 && A.prof.omcc_run == 160u && B.prof.omcc_run == 160u,
		       "rl: profile, another device presenting another OMCC version: re-registers, named persona (and the identity "
		       "options that chose it), the version the module runs unchanged");
	}
	omcid_test_lib_base();   /* the tests' library current again */
	/* the answer rule */
	expect(str_eq(plan(ptu, NULL, acc, NULL), "policy") && !P.nref && str_eq(plan(acc, NULL, ptu, NULL), "policy"),
	       "rl: profile, the custom profile's answer rule over the device's (and back) re-registers, named policy");
	expect(str_eq(plan(ptu, NULL, acc_same, NULL), "-") && !P.nref,
	       "rl: profile, the answer rule the device already has re-registers nothing");
	expect(str_eq(plan(ptu, NULL, acc_bad, NULL), "-") && ref_is("policy", "1 of its rows is refused"),
	       "rl: profile, an answer rule that is no rule is refused (named), nothing re-registers");
	expect(str_eq(plan(pt, NULL, ptu, NULL), "-") && !P.nref,
	       "rl: profile, the persona option naming an empty custom profile over the same identity moves nothing the OLT sees");
	/* the rows the OLT must re-read */
	expect(str_eq(plan(ptu, NULL, qrk, NULL), "policy") && !P.nlive && !P.nref &&
	       str_eq(plan(ptu, NULL, qrk_off, NULL), "policy"),
	       "rl: profile, a policy item that adds or sets aside an answer rule re-registers, named policy");
	expect(str_eq(plan(ptu, NULL, qrk_same, NULL), "-") && !P.nref,
	       "rl: profile, a policy item the device already states re-registers nothing");
	expect(str_eq(plan(ptu, NULL, qrk_bad, NULL), "-") && ref_is("policy", "1 of its rows is refused") &&
	       str_eq(plan(ptu, NULL, qrk_mix, NULL), "policy") && ref_is("policy", "1 of its rows is refused"),
	       "rl: profile, a policy item that is no item is refused and moves nothing; beside a good item the good one applies");
	expect(str_eq(plan(ptu, NULL, att, NULL), "attr") && !P.nref,
	       "rl: profile, an attribute row re-registers, named attr");
	expect(str_eq(plan(ptu, NULL, att_unk, NULL), "-") && ref_is("attr", "1 of its rows is refused"),
	       "rl: profile, an attribute row of a class omcid does not model is refused, nothing re-registers");
	expect(str_eq(plan(ptu, NULL, cls, NULL), "-") && !P.nref,
	       "rl: profile, a class row under a device that reads no class set (its own rule) moves no answer: nothing "
	       "re-registers");
	expect(str_eq(plan(ptu, NULL, fct, NULL), "fact") && !P.nref,
	       "rl: profile, a switch that sets the device's answer policy aside re-registers, named fact");
	/* live: the fixed answers and the Dying Gasp rule */
	expect(str_eq(plan(ptu, NULL, ans, NULL), "-") && live_is("answer") && !P.nref &&
	       str_eq(plan(ans, NULL, ans2, NULL), "-") && live_is("answer") &&
	       str_eq(plan(ans2, NULL, ans2, NULL), "-") && !P.nlive,
	       "rl: profile, the custom profile's answer rows are live (the next request is answered so): no re-registration");
	expect(str_eq(plan(ptu, NULL, ans_bad, NULL), "-") && !P.nlive && ref_is("answer", "1 of its rows is refused"),
	       "rl: profile, an answer row that is no row is refused and changes nothing");
	expect(str_eq(plan(ptu, NULL, dg, NULL), "-") && live_is("policy") && !P.nref &&
	       str_eq(plan(ptu, NULL, dg_same, NULL), "-") && !P.nlive,
	       "rl: profile, the Dying Gasp rule is live; the rule the device already has changes nothing");
	expect(str_eq(plan(ptu, NULL, dg_bad, NULL), "-") && !P.nlive && ref_is("policy", "1 of its rows is refused"),
	       "rl: profile, a Dying Gasp item that is neither on nor off is refused (named)");
	expect(str_eq(plan(ptu, NULL, lab, NULL), "-") && live_is("label") && !P.nref &&
	       str_eq(plan(lab, NULL, lab2, NULL), "-") && live_is("label") && str_eq(plan(lab, NULL, lab, NULL), "-") && !P.nlive,
	       "rl: profile, the custom profile's label is live (the status shows it; the OLT never reads it): no re-registration");
	/* several at once: each changed option named, in the table's order; the live one beside them */
	expect(str_eq(plan(ptu, NULL, two, NULL), "policy") && live_is("answer") && !P.nref,
	       "rl: profile, two items that move the profile name their list once, the live answer row beside them");
	expect(str_eq(plan(two, NULL, two, NULL), "-") && !P.nlive && !P.nref, "rl: profile, the same profile -> nothing");
#undef PT
#undef PTU
#undef RT
#undef RO
#undef RTU
#undef RC
#undef ENDKV
}
OMCID_UTEST(t_rl_plan_profile);

/* ---------------------------------------------------------------------------------------------- the driver model */
static struct omci_ctx C;
static struct {
	u32 line, state;
	bool get_fail, off_fail, sn_get_fail, set_noop;
	int on_fail;                   /* switch-ons that fail before one succeeds */
	u8 sn[8], pw[10];
	u64 clock;
	u32 n;
	char log[64][40];
	u64 t_off, t_on;               /* the clock at the last switch-off / -on */
	int sn_set_line, pw_set_line;  /* the line state when the serial / password were set (-1 = never) */
	int build_rc;
	bool went_off;                 /* a switch-off happened (SET 0 accepted) */
	u32 lpe, lan_off;              /* LAN-port enables; LAN-port calls (enable / cfg set) while the line was switched off */
	u32 onu_id;                    /* FIO_GTC_STATUS_GET word 7 */ /*@ TASKS #688 */
	u8 dg_msg[13];                 /* the last FIO_GTC_PLOAM_SEND's bytes */
} D;

static void lg(const char *s)
{
	if (D.n < ARRAY_LEN(D.log))
		strlcpy(D.log[D.n++], s, sizeof D.log[0]);
}

static int fk(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	char b[40];
	u32 v = 0;
	(void)ctx; (void)fd;
	if (data && size >= 4)
		memcpy(&v, data, 4);
	switch (cmd) {
	case OMCID_IOC_ONU_LINE_ENABLE_GET:
		lg("leg");
		if (D.get_fail)
			return -1;
		memcpy(data, &D.line, 4);
		return 0;
	case OMCID_IOC_ONU_LINE_ENABLE_SET:
		snprintf(b, sizeof b, "les %u", v);
		lg(b);
		if (!v && D.off_fail)
			return -1;
		if (v && D.on_fail > 0) {
			D.on_fail--;
			return -1;
		}
		D.line = v;
		if (v) D.t_on = D.clock; else D.t_off = D.clock;
		if (!v) D.went_off = true;
		return 0;
	case OMCID_IOC_GTC_SN_GET:
		lg("sng");
		if (D.sn_get_fail)
			return -1;
		memcpy(data, D.sn, 8);
		return 0;
	case OMCID_IOC_GTC_PW_GET:
		lg("pwg");
		memcpy(data, D.pw, 10);
		return 0;
	case OMCID_IOC_GTC_SN_SET:
		lg("sns");
		if (!D.set_noop)
			memcpy(D.sn, data, 8);
		D.sn_set_line = (int)D.line;
		return 0;
	case OMCID_IOC_GTC_PW_SET:
		lg("pws");
		if (!D.set_noop)
			memcpy(D.pw, data, 10);
		D.pw_set_line = (int)D.line;
		return 0;
	case OMCID_IOC_PLOAM_STATE_GET: {
		u32 st[3] = { D.state, 4, 1000 };
		lg("stg");
		memcpy(data, st, sizeof st);
		return 0;
	}
	case OMNG_LINE_FIO_GTC_STATUS_GET:             /* the Dying_Gasp's ONU-ID */ /*@ TASKS #688 */
		lg("gtcst");
		if (size != OMNG_LINE_GTC_STATUS_SIZE)
			return -1;
		memset(data, 0xaa, size);
		((u8 *)data)[28] = (u8)(D.onu_id >> 24); ((u8 *)data)[29] = (u8)(D.onu_id >> 16);
		((u8 *)data)[30] = (u8)(D.onu_id >> 8); ((u8 *)data)[31] = (u8)D.onu_id;
		return 0;
	case OMNG_LINE_FIO_GTC_PLOAM_SEND:
		lg("dgs");
		if (size != 13)
			return -1;
		memcpy(D.dg_msg, data, 13);
		return 0;
	case OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_SET:
		lg("excq");
		return 0;
	case OMCID_IOC_LAN_PORT_ENABLE:
		lg("lpe");
		D.lpe++;
		if (D.went_off && !D.line)
			D.lan_off++;
		return 0;
	case OMCID_IOC_LAN_PORT_CFG_SET:
		lg("lpcs");
		if (D.went_off && !D.line)
			D.lan_off++;
		return 0;
	case OMCID_IOC_GPE_SCE_VERSION_GET:
		lg("scever");
		if (data)
			memset(data, 0, size);
		return 0;
	default:
		if (data && (cmd >> 30) & 2u)        /* a read: zeros */
			memset(data, 0, size);
		return 0;
	}
}

/* omci_api_issue's seam (the multicast core issues through it): the same recorder, on the onu fd */
static int fk0(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	return fk(ctx, OMCID_FD_ONU, cmd, data, size);
}

static void fsleep(void *u, u32 ms) { char b[24]; (void)u; D.clock += ms; snprintf(b, sizeof b, "sleep %u", ms); lg(b); }
static u64 fnow(void *u) { (void)u; return D.clock; }
static void fdrain(void *u) { (void)u; lg("drain"); }
/* the teardown as ME 11's shutdown does it (its port's uni_port_en cleared: LAN_PORT_CFG_SET), the build as ME 11's
 * admin-unlocked create does it (FIO_LAN_PORT_ENABLE) — t_rereg_lan_order runs the REAL ones */
static void fteardown(void *u)
{
	u32 cfg[13];
	(void)u;
	D.clock += 30;
	lg("teardown");
	memset(cfg, 0, sizeof cfg);
	(void)omci_api_issue(&C, OMCID_IOC_LAN_PORT_CFG_SET, cfg, sizeof cfg);
}
static int fbuild(void *u)
{
	u32 port = 0;
	(void)u;
	D.clock += 50;
	lg("build");
	(void)omci_api_issue(&C, OMCID_IOC_LAN_PORT_ENABLE, &port, 4);
	return D.build_rc;
}

static void dreset(u32 line)
{
	memset(&D, 0, sizeof D);
	D.line = line;
	D.state = 5;
	D.onu_id = 7;
	D.sn_set_line = D.pw_set_line = -1;
	memcpy(D.sn, "SYNT\x00\x00\x00\x01", 8);
	memcpy(D.pw, "OLDPLOAM01", 10);
	memset(&C, 0, sizeof C);
	C.dev_issue_fd = fk;
	C.dev_issue = fk0;
}

/* the log as "a b c" up to (not including) the first api_start read */
static const char *seq(void)
{
	static char b[512];
	strbuf sb;
	sb_init(&sb, b, sizeof b);
	for (u32 i = 0; i < D.n && !str_eq(D.log[i], "scever"); i++)
		sb_printf(&sb, "%s%s", i ? " " : "", D.log[i]);
	return b;
}

static bool logged(const char *w)
{
	for (u32 i = 0; i < D.n; i++)
		if (str_eq(D.log[i], w))
			return true;
	return false;
}

static void t_rereg_seq(void)
{
	struct omcid_rr_ops ops = { NULL, fsleep, fnow, fdrain, fteardown, fbuild };
	struct omcid_rr_res r;

	/*@ TASKS #688 (W1107): step 3 never sends a Dying_Gasp — not with no persona, not under one whose OEM announces a clean
	 * stop (the FGW6), not under ma5671a_own — in O5 with an ONU-ID: 7.5.1's leave exactly (no PLOAM read, no send, no
	 * wait), the 200 ms count from the line off. On the MEO Nokia OLT a Dying_Gasp before a quick return delayed
	 * re-admission (ISSUE_MEO_NOKIA_REJOIN.md §5) */
	static const char *const who[] = { NULL, "fgw6", "ma5671a_own" };
	for (u32 i = 0; i < ARRAY_LEN(who); i++) {
		const struct omcid_persona *p = who[i] ? omcid_persona_find(who[i]) : NULL;
		char what[224];
		omcid_test_persona_set(p);
		dreset(1);
		omcid_rereg_run(&C, NULL, &ops, &r);
		omcid_test_persona_set(NULL);
		snprintf(what, sizeof what, "rereg: %s, in O5 -> no Dying_Gasp, no PLOAM read: the teardown (line on), line off, read back, "
			 "drain, 200 ms, line on, read back, THEN the build", who[i] ? who[i] : "no persona");
		expect((!who[i] || p) && str_eq(seq(), "leg teardown lpcs les 0 leg drain sleep 200 les 1 leg build lpe") &&
		       r.dg == OMNG_LINE_DG_OFF && !logged("stg") && !logged("gtcst") && !logged("dgs"), what);
	}
	expect(D.lpe == 1 && D.lan_off == 0,
	       "rereg: ORDER — the teardown's port clear before the switch-off, the build's enable after the switch-on");
	expect(r.line == 1 && r.down && r.up && !r.retried && r.build_rc == 0 && D.t_on - D.t_off >= OMCID_REREG_GAP_MS,
	       "rereg: cycled, >= 200 ms off");
	expect(str_eq(omcid_rr_line_word(&r), "cycled") && D.line == 1, "rereg: the line ends ON");
	{
		bool apistart = false;
		for (u32 i = 0; i < D.n; i++)
			apistart |= str_eq(D.log[i], "scever");
		expect(apistart, "rereg: omci_api_start ran after the line (a new process's last start-up step)");
	}

	dreset(0);                                   /* the bench's no_gpei: the line not enabled */
	omcid_rereg_run(&C, NULL, &ops, &r);
	expect(str_eq(seq(), "leg teardown lpcs drain build lpe") && r.line == 0 && !r.down,
	       "rereg: a line that was not enabled is not switched off (teardown, build: a boot's first omcid's order)");
	expect(str_eq(omcid_rr_line_word(&r), "not_enabled"), "rereg: line word not_enabled");

	dreset(1);
	D.off_fail = true;
	omcid_rereg_run(&C, NULL, &ops, &r);
	expect(str_eq(seq(), "leg teardown lpcs les 0 leg drain build lpe") && !r.down && r.up,
	       "rereg: the switch-off refused: no switch-on (the build meets the line on)");
	expect(str_eq(omcid_rr_line_word(&r), "not_off"), "rereg: line word not_off");

	dreset(1);
	D.on_fail = 1;
	omcid_rereg_run(&C, NULL, &ops, &r);
	expect(r.retried && r.up && D.line == 1 && D.lpe == 1 && D.lan_off == 0,
	       "rereg: the switch-on retried once (never left off), the build after it");

	dreset(1);
	D.on_fail = 5;
	omcid_rereg_run(&C, NULL, &ops, &r);
	expect(r.retried && !r.up && str_eq(omcid_rr_line_word(&r), "failed"), "rereg: the switch-on failed twice = failed");
	expect(r.build_rc == 0 && D.lpe == 1, "rereg: a line that cannot be switched on: the MIB is built anyway (documented)");

	dreset(1);
	D.get_fail = true;
	omcid_rereg_run(&C, NULL, &ops, &r);
	expect(r.line == -1 && str_eq(seq(), "leg teardown lpcs drain build lpe"), "rereg: an unreadable line is not touched");

	dreset(1);
	D.build_rc = -13;
	omcid_rereg_run(&C, NULL, &ops, &r);
	expect(r.build_rc == -13 && r.up && D.line == 1 && !logged("scever"),
	       "rereg: a failed build: the line is on (before it), no omci_api_start");

	/*@ the multicast core's start-up step runs again AFTER the MIB build, whose omci_mcc_reset (mcast_reset) forgets the io
	 * the socket set up — omcid_exec_diff's config-change step found it skipped (2026-10-16: the exception queue and the SCE
	 * VLAN-unaware row only in the restarted process) */
	{
		struct omci_mcc_io io = { NULL, NULL, NULL };
		bool excq = false;
		dreset(1);
		(void)omci_mcc_init(&C, &io);
		omci_mcc_reset();                        /* what the MIB build does */
		D.n = 0;
		omcid_rereg_run(&C, NULL, &ops, &r);
		for (u32 i = 0; i < D.n; i++)
			excq |= str_eq(D.log[i], "excq");
		expect(excq && r.start_rc == 0, "rereg: the multicast exception queue is set again after the MIB build forgot the io");
	}
}
OMCID_UTEST(t_rereg_seq);

/* ---------------------------------------------------------------------------------------------- credentials */ /*@ W762 */
static void t_rereg_cred(void)
{
	static const char *tok_new = "0x4e 0x45 0x57 0x50 0x4c 0x4f 0x41 0x4d 0x30 0x31";   /* NEWPLOAM01 */
	static const char *tok_old = "0x4f 0x4c 0x44 0x50 0x4c 0x4f 0x41 0x4d 0x30 0x31";   /* OLDPLOAM01 */
	static const struct kv ploam[] = {
		{ "gpon.ploam.rogue_msg_id_upstream_reset", "255" }, { "gpon.ploam.rogue_msg_repeat_upstream_reset", "3" },
		{ "gpon.ploam.rogue_msg_id_device_reset", "255" }, { "gpon.ploam.rogue_msg_repeat_device_reset", "3" },
		{ "gpon.ploam.rogue_msg_enable", "0" }, { "gpon.ploam.ploam_timeout_1", "10" }, { "gpon.ploam.ploam_timeout_2", "10" },
		/*@ W922 step 4: the RETIRED option, holding another password — never read (the vendor default is) */
		{ "gpon.ploam.nPassword", "0x51 0x58 0x43 0x41 0x4e 0x41 0x52 0x59 0x37 0x37" }, { NULL, NULL } };
	struct kv env_both[] = { { "nSerial", "SYNT12345678" }, { "nPassword", tok_new }, { NULL, NULL } };
	struct kv env_pw[] = { { "nSerial", "SYNT00000001" }, { "nPassword", tok_new }, { NULL, NULL } };
	struct kv env_same[] = { { "nSerial", "SYNT00000001" }, { "nPassword", tok_old }, { NULL, NULL } };
	struct kv env_nopw[] = { { "nSerial", "SYNT00000001" }, { NULL, NULL } };
	struct kv env_badsn[] = { { "nSerial", "SY*T12345678" }, { "nPassword", tok_old }, { NULL, NULL } };
	static struct tio t;
	struct omcid_cfg_io io = { &t, t_uci, t_env, t_file, NULL, 0 };   /*@ no netifd (W1035) */
	struct omcid_rr_ops ops = { NULL, fsleep, fnow, fdrain, fteardown, fbuild };
	struct omcid_rr_res r;
	struct omcid_cred c;
	char line[512];
	t.uci = ploam;

	/* both differ: set inside the line-off window, read back, one log line without the values */
	dreset(1);
	t.env = env_both;
	memset(&c, 0, sizeof c);
	c.asked = true;
	omcid_cred_plan(&C, &io, &c);
	expect(c.sn && c.pw && c.sn_form && c.pw_form && c.outcome == OMCID_CRED_NONE, "cred: both differ from the driver");
	omcid_rereg_run(&C, &c, &ops, &r);
	expect(c.outcome == OMCID_CRED_SET && D.sn_set_line == 0 && D.pw_set_line == 0, "cred: set while the line is OFF");
	expect(D.lpe == 1 && D.lan_off == 0, "cred: the credentials add no LAN-port call to the line-off window");
	expect(memcmp(D.sn, "SYNT\x12\x34\x56\x78", 8) == 0 && memcmp(D.pw, "NEWPLOAM01", 10) == 0,
	       "cred: the driver holds the next boot's bytes");
	omcid_cred_line(&c, line, sizeof line);
	expect(strstr(line, "GPON serial and PLOAM password applied live") && !strstr(line, "NEWPLOAM01") &&
	       !strstr(line, "SYNT1234") && !strstr(line, "0x4e"), "cred: one line, no value");
	expect(str_eq(omcid_cred_word(&c), "set"), "cred: reply word set");

	/* a refused / empty gpon.ploam option no longer costs the password — the boot hands gtccs the registry's default for
	 * it, so the live plan takes the password as the next boot will */ /*@ W1023 */
	{
		static const struct kv ploam_bad[] = {
			{ "gpon.ploam.rogue_msg_id_upstream_reset", "255" }, { "gpon.ploam.rogue_msg_repeat_upstream_reset", "4" },
			{ "gpon.ploam.rogue_msg_id_device_reset", "255" }, { "gpon.ploam.rogue_msg_repeat_device_reset", "3" },
			{ "gpon.ploam.rogue_msg_enable", "0" }, { "gpon.ploam.ploam_timeout_1", "x1 2" }, { NULL, NULL } };
		dreset(1);
		t.uci = ploam_bad;
		t.env = env_both;
		memset(&c, 0, sizeof c);
		c.asked = true;
		omcid_cred_plan(&C, &io, &c);
		expect(c.pw && c.pw_form, "cred: a refused / two-word / absent ploam option does not cost the password (W1023)");
		t.uci = ploam;
	}

	/* only the password differs: the serial is not set */
	dreset(1);
	t.env = env_pw;
	memset(&c, 0, sizeof c);
	c.asked = true;
	omcid_cred_plan(&C, &io, &c);
	expect(!c.sn && c.pw, "cred: the serial equal to the driver's is not set");

	/* the same values: nothing */
	dreset(1);
	t.env = env_same;
	memset(&c, 0, sizeof c);
	c.asked = true;
	omcid_cred_plan(&C, &io, &c);
	expect(c.outcome == OMCID_CRED_SAME && !c.sn && !c.pw, "cred: the same values = nothing to set");

	/*@ no env nPassword: the vendor default (W922 step 4; onu.sh's uci fallback gpon.ploam.nPassword, shipped with that value, is
	 * retired — a value left in it is not read) */
	dreset(1);
	t.env = env_nopw;
	memset(&c, 0, sizeof c);
	c.asked = true;
	omcid_cred_plan(&C, &io, &c);
	expect(c.pw && memcmp(c.pwb, "0000000000", 10) == 0, "cred: the vendor default when the env has none (the retired option unread)");

	/* a serial in a form the driver bytes are not certain of: left to the boot */
	dreset(1);
	t.env = env_badsn;
	memset(&c, 0, sizeof c);
	c.asked = true;
	omcid_cred_plan(&C, &io, &c);
	expect(!c.sn_form && !c.sn, "cred: a serial with '*' is left to the boot");
	omcid_cred_line(&c, line, sizeof line);
	expect(strstr(line, "not 4 characters + 8 hex digits") != NULL, "cred: the form note is logged");

	/* O7: never live */
	dreset(1);
	D.state = 7;
	t.env = env_both;
	memset(&c, 0, sizeof c);
	c.asked = true;
	omcid_cred_plan(&C, &io, &c);
	expect(c.outcome == OMCID_CRED_O7 && !c.sn && !c.pw, "cred: O7 = not live");

	/* the line could not be switched off: nothing set inside a registration */
	dreset(1);
	D.off_fail = true;
	t.env = env_both;
	memset(&c, 0, sizeof c);
	c.asked = true;
	omcid_cred_plan(&C, &io, &c);
	omcid_rereg_run(&C, &c, &ops, &r);
	expect(c.outcome == OMCID_CRED_NOT_OFF && D.sn_set_line == -1 && D.pw_set_line == -1,
	       "cred: a line that stays on is never written under");

	/* the line not enabled: set only */
	dreset(0);
	memset(&c, 0, sizeof c);
	c.asked = true;
	omcid_cred_plan(&C, &io, &c);
	omcid_rereg_run(&C, &c, &ops, &r);
	expect(c.outcome == OMCID_CRED_SET_LINE_OFF && D.sn_set_line == 0, "cred: a line not enabled: the values only");

	/* the set does not hold: FAILED (the effect is verified, not the return code) */
	dreset(1);
	D.set_noop = true;
	memset(&c, 0, sizeof c);
	c.asked = true;
	omcid_cred_plan(&C, &io, &c);
	omcid_rereg_run(&C, &c, &ops, &r);
	expect(c.outcome == OMCID_CRED_FAILED && D.line == 1, "cred: a set the driver does not keep = FAILED, line on again");

	/* not asked: the driver is not even read */
	dreset(1);
	memset(&c, 0, sizeof c);
	omcid_cred_plan(&C, &io, &c);
	expect(D.n == 0 && str_eq(omcid_cred_word(&c), "not_asked"), "cred: not asked = nothing read");
	omcid_cred_wipe(&c);
}
OMCID_UTEST(t_rereg_cred);

/* the re-registration's values are the boot's — a CONFIGURED serial / password the driver can take
 * wins over a different env anchor; a blank configuration takes the anchor; a configured value the driver cannot take falls to
 * the anchor too (never half-applied). Synthetic values only. */ /*@ W922 (TASKS #657 D2 step 1) */
static void t_rereg_cred_config(void)
{
	static const char *tok_env = "0x45 0x4e 0x56 0x50 0x4c 0x4f 0x41 0x4d 0x30 0x31";   /* ENVPLOAM01 */
#define PLOAM7 { "gpon.ploam.rogue_msg_id_upstream_reset", "255" }, { "gpon.ploam.rogue_msg_repeat_upstream_reset", "3" }, \
		{ "gpon.ploam.rogue_msg_id_device_reset", "255" }, { "gpon.ploam.rogue_msg_repeat_device_reset", "3" }, \
		{ "gpon.ploam.rogue_msg_enable", "0" }, { "gpon.ploam.ploam_timeout_1", "10" }, { "gpon.ploam.ploam_timeout_2", "10" }
	static const struct kv cfg_both[] = { PLOAM7, { "gpon.onu.nSerial", " CNFG0a0b0c0d " }, { "gpon.onu.ploam_password", "CFGPLOAM01" },
					      { NULL, NULL } };
	static const struct kv cfg_hex[] = { PLOAM7, { "gpon.onu.nSerial", "434e46470a0b0c0d" }, { "gpon.onu.ploam_password_fmt", "hex" },
					     { "gpon.onu.ploam_password", "00 11 22 33 44 55 66 77 88 99" }, { NULL, NULL } };
	static const struct kv cfg_space[] = { PLOAM7, { "gpon.onu.ploam_password", " CFG " }, { NULL, NULL } };
	static const struct kv cfg_bad[] = { PLOAM7, { "gpon.onu.nSerial", "CN*G0a0b0c0d" }, { "gpon.onu.ploam_password", "TOOLONGPASSWD" },
					     { NULL, NULL } };
	static const struct kv cfg_blank[] = { PLOAM7, { "gpon.onu.nSerial", "" }, { "gpon.onu.ploam_password", "" }, { NULL, NULL } };
#undef PLOAM7
	struct kv env[] = { { "nSerial", "ENVS12345678" }, { "nPassword", tok_env }, { NULL, NULL } };
	static struct tio t;
	struct omcid_cfg_io io = { &t, t_uci, t_env, t_file, NULL, 0 };   /*@ no netifd (W1035) */
	struct omcid_cred c;
	t.env = env;

	/* configured serial (trimmed, as config_onu reads it) and text password: both win over the env anchors */
	dreset(1);
	t.uci = cfg_both;
	memset(&c, 0, sizeof c);
	c.asked = true;
	omcid_cred_plan(&C, &io, &c);
	expect(c.sn_form && c.pw_form && memcmp(c.snb, "CNFG\x0a\x0b\x0c\x0d", 8) == 0 && memcmp(c.pwb, "CFGPLOAM01", 10) == 0,
	       "cred W922: the configured serial and password win over the env anchors");
	/* the other notations: 16 hex digits, the hex password */
	dreset(1);
	t.uci = cfg_hex;
	memset(&c, 0, sizeof c);
	c.asked = true;
	omcid_cred_plan(&C, &io, &c);
	expect(memcmp(c.snb, "CNFG\x0a\x0b\x0c\x0d", 8) == 0 && memcmp(c.pwb, "\x00\x11\x22\x33\x44\x55\x66\x77\x88\x99", 10) == 0,
	       "cred W922: the 16-hex serial and the hex password, decoded as the boot decodes them");
	/* a text password keeps its spaces (read RAW) */
	dreset(1);
	t.uci = cfg_space;
	memset(&c, 0, sizeof c);
	c.asked = true;
	omcid_cred_plan(&C, &io, &c);
	expect(c.pw_form && memcmp(c.pwb, " CFG \0\0\0\0\0", 10) == 0 && memcmp(c.snb, "ENVS\x12\x34\x56\x78", 8) == 0,
	       "cred W922: a text password with spaces at either end; no configured serial = the env anchor");
	/* configured values the driver cannot take: the env anchors, as the boot */
	dreset(1);
	t.uci = cfg_bad;
	memset(&c, 0, sizeof c);
	c.asked = true;
	omcid_cred_plan(&C, &io, &c);
	expect(memcmp(c.snb, "ENVS\x12\x34\x56\x78", 8) == 0 && memcmp(c.pwb, "ENVPLOAM01", 10) == 0,
	       "cred W922: an unusable configured serial / password falls to the env anchors");
	/* blank options: the env anchors */
	dreset(1);
	t.uci = cfg_blank;
	memset(&c, 0, sizeof c);
	c.asked = true;
	omcid_cred_plan(&C, &io, &c);
	expect(memcmp(c.snb, "ENVS\x12\x34\x56\x78", 8) == 0 && memcmp(c.pwb, "ENVPLOAM01", 10) == 0,
	       "cred W922: a blank configuration takes the env anchors");
	omcid_cred_wipe(&c);
}
OMCID_UTEST(t_rereg_cred_config);

/* ---------------------------------------------------------------------------------------------- the rebuild's order */
static u32 g_apply_at;
static struct cap g_cap;
static void apply_mark(struct omci_ctx *ctx, void *user) { (void)ctx; (void)user; g_apply_at = g_cap.total; }

static void t_rereg_rebuild(void)
{
	static struct mib m;
	u32 i, i_cleanup = 0, i_cap = 0, i_ev = 0;
	cap_ctx(&C, &m, &g_cap);
	(void)mib_init_ex(&C, &m);
	g_cap.n = g_cap.total = 0;
	g_apply_at = 0;
	omcid_rereg_teardown(&C, &m);
	(void)omcid_rereg_build(&C, &m, apply_mark, NULL);
	for (i = 0; i < g_cap.n; i++) {
		if (g_cap.ev[i].cmd == OMCID_IOC_GPE_FWD_TABLES_CLEANUP && !i_cleanup)
			i_cleanup = i + 1;
		if (g_cap.ev[i].cmd == OMCID_IOC_GPE_CAPABILITY_GET && !i_cap)
			i_cap = i + 1;
		if (g_cap.ev[i].cmd == OMCID_IOC_ONU_TEST_MODE_SET && !i_ev)
			i_ev = i + 1;
	}
	expect(i_cleanup && i_cap && i_ev, "rebuild: the old MIB's api tail, the capability read and the event start ran");
	expect(i_cleanup < i_cap && g_apply_at >= i_cleanup && g_apply_at < i_cap,
	       "rebuild: a restart's order — teardown, the new configuration, the start-up's driver steps, the MIB");
	expect(m.me_count > 0, "rebuild: the MIB is built again");
}
OMCID_UTEST(t_rereg_rebuild);

/*@ ------------------------------------------------------------------------- THE ORDER over a REAL teardown + build
 * TASKS #620. The rule: no LAN-port call (FIO_LAN_PORT_ENABLE / _DISABLE, a FIO_LAN_PORT_CFG_SET clearing uni_port_en)
 * between FIO_ONU_LINE_ENABLE_SET 0 and SET 1. Why: mod_onu's per-port handler refreshes the port's cached link status
 * only while the line flag is set (W795 §0: 7.5.1 anon@0x48720's gate @0x48ba4, ours lan_port_en @0x50500), so a toggle
 * with the line off leaves the cache stale and the enable never re-activates the port's module — bench r654 2026-10-17:
 * `onules 0; lan_port_disable 0; lan_port_enable 0; onules 1` left the host link's receive path dead 4 of 4. Here the REAL
 * omcid_rereg_teardown / omcid_rereg_build run on a PPTP template (fixtures/mibs/data_1g_8q_us1280_ds512.ini: one ME 11,
 * admin unlocked) under omcid_rereg_run, against a driver that keeps the line flag and the LAN ports (uni_port_en as
 * lct.sh / onu.sh left it: on). The detector is proven on two wrong orders first, each run through the drain hook (the
 * one hook inside the line-off window): r654's (teardown + build there) and the teardown alone there. */
static long lo_read_file(const char *path, char *buf, u32 cap)
{
#if defined(__mips__)
	return io_read_file(path, buf, cap);
#else
	FILE *f = fopen(path, "rb");
	size_t n;
	if (!f)
		return -1;
	n = fread(buf, 1, cap - 1, f);
	fclose(f);
	buf[n] = 0;
	return (long)n;
#endif
}

static char g_lo_tmpl[32768];
static u32 g_lo_len;
static struct omcid_mibfile_res g_lo_res;
static int lo_tmpl(struct omci_ctx *ctx, struct mib *m) { return omcid_mibfile_load(ctx, m, g_lo_tmpl, g_lo_len, &g_lo_res); }

static struct {
	u32 line;
	bool went_off;
	struct lan_port_cfg_751 cfg[8];
	struct lan_port_status st[8];
	char ev[128];                  /* the order: O line off, N line on, C a CFG_SET clearing uni_port_en, E enable, D disable,
					* V the host link's GPE LAN-port row (table 67, row 0) written with its valid bit clear */ /*@ W1035 */
	u32 nev, lpe, lan_off;
	u64 clock;
} L;
static struct cap g_lo_cap;

static void lo_ev(char c)
{
	if (L.nev + 1 < sizeof L.ev)
		L.ev[L.nev++] = c;
	if (c != 'O' && c != 'N' && L.went_off && !L.line)
		L.lan_off++;
}

static int lo_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	u32 i = data && size >= 4 ? *(u32 *)data & 7u : 0;
	(void)cap_issue(ctx, cmd, data, size);   /* the GPE table rows (the LAN-port row ME 11 writes) */
	switch (cmd) {
	case OMCID_IOC_ONU_LINE_ENABLE_GET:
		memcpy(data, &L.line, 4);
		break;
	case OMCID_IOC_ONU_LINE_ENABLE_SET:
		L.line = *(u32 *)data != 0;      /* 7.5.1 onu_line_enable_set stores word != 0 */ /*@ W795 §2 */
		if (!L.line)
			L.went_off = true;
		lo_ev(L.line ? 'N' : 'O');
		break;
	case OMCID_IOC_LAN_PORT_CFG_GET:
		memcpy(data, &L.cfg[i], sizeof L.cfg[i]);
		break;
	case OMCID_IOC_LAN_PORT_CFG_SET:
		memcpy(&L.cfg[i], data, sizeof L.cfg[i]);
		L.st[i].uni_port_en = L.cfg[i].uni_port_en;
		if (!L.cfg[i].uni_port_en)
			lo_ev('C');
		break;
	case OMCID_IOC_LAN_PORT_STATUS_GET:
		L.st[i].index = i;
		L.st[i].mode = L.cfg[i].mode;
		memcpy(data, &L.st[i], sizeof L.st[i]);
		break;
	case OMCID_IOC_LAN_PORT_ENABLE:
		L.st[i].uni_port_en = L.cfg[i].uni_port_en = 1;
		L.lpe++;
		lo_ev('E');
		break;
	case OMCID_IOC_LAN_PORT_DISABLE:
		L.st[i].uni_port_en = L.cfg[i].uni_port_en = 0;
		lo_ev('D');
		break;
	case OMCID_IOC_GPE_TABLE_ENTRY_SET: {
		const u32 *w = (const u32 *)data;   /* id, instance, index, nil, data word 0 (bit 31 = valid) */
		if (size >= 20 && w[0] == OMCID_GPE_TBL_LAN_PORT && w[2] == 0 && !(w[4] & 0x80000000u))
			lo_ev('V');
		break;
	}
	case OMCID_IOC_ONU_PORTMAP_GET: {
		struct onu_portmap pm = { 4, { 0, 1, 2, 3 } };
		memcpy(data, &pm, sizeof pm);
		break;
	}
	default:
		break;
	}
	return 0;
}

static struct omci_ctx g_lo_ctx;
static struct mib g_lo_mib;
static void lo_sleep(void *u, u32 ms) { (void)u; L.clock += ms; }
static u64 lo_now(void *u) { (void)u; return L.clock; }
static void lo_teardown(void *u) { (void)u; omcid_rereg_teardown(&g_lo_ctx, &g_lo_mib); }
static int lo_build(void *u) { (void)u; return omcid_rereg_build(&g_lo_ctx, &g_lo_mib, NULL, NULL); }
static void lo_rebuild_in_window(void *u) { (void)u; lo_teardown(NULL); (void)lo_build(NULL); }   /* r654's order */
static void lo_teardown_in_window(void *u) { lo_teardown(u); }                                    /* the teardown alone */

/* a fresh driver (line on, the four ports on in TBI-PHY mode) + a MIB built from the template with the line on, then the
 * re-registration with the given ops; the order string in L.ev */
static u16 g_lo_uni = 0x0101;    /* the template's ME 11 / 264 instance: 0x0101 = LAN 0 = the host link; 0x0102 = LAN 1 */
static bool lo_run(const struct omcid_rr_ops *ops, struct omcid_rr_res *r)
{
	memset(&L, 0, sizeof L);
	L.line = 1;
	for (u32 i = 0; i < 8; i++) {
		L.cfg[i].index = i;
		L.cfg[i].mode = 15;
		L.cfg[i].uni_port_en = 1;
		L.st[i].uni_port_en = 1;
	}
	cap_ctx(&g_lo_ctx, &g_lo_mib, &g_lo_cap);
	g_lo_cap.fake = true;
	g_lo_ctx.dev_issue = lo_issue;
	omcid_run_defaults(&g_lo_ctx);
	g_lo_ctx.run.tmpl_load = lo_tmpl;
	if (omcid_rereg_build(&g_lo_ctx, &g_lo_mib, NULL, NULL) != 0 || g_lo_res.err != 0 || !mib_me_find(&g_lo_mib, 11, g_lo_uni))
		return false;
	L.nev = 0;
	L.lpe = 0;
	omcid_rereg_run(&g_lo_ctx, NULL, ops, r);
	L.ev[L.nev] = 0;
	return true;
}

/* the events between the switch-off and the switch-on ("" when the line was never cycled) */
static const char *lo_window(void)
{
	static char w[128];
	const char *o = strchr(L.ev, 'O'), *n = o ? strchr(o, 'N') : NULL;
	u32 k = 0;
	w[0] = 0;
	if (!o || !n)
		return w;
	for (const char *q = o + 1; q < n && k + 1 < sizeof w; q++)
		w[k++] = *q;
	w[k] = 0;
	return w;
}

/* the template with its UNI (ME 11 + ME 264) moved to instance `uni` */
static void lo_tmpl_uni(const char *base, long n, u16 uni)
{
	char from11[16], from264[16], to11[16], to264[16], *p;
	memcpy(g_lo_tmpl, base, (size_t)n + 1);
	g_lo_len = (u32)n;
	g_lo_uni = uni;
	snprintf(from11, sizeof from11, "\n11 0x0101 ");
	snprintf(from264, sizeof from264, "\n264 0x0101 ");
	snprintf(to11, sizeof to11, "\n11 0x%04x ", uni);
	snprintf(to264, sizeof to264, "\n264 0x%04x ", uni);
	if ((p = strstr(g_lo_tmpl, from11)))
		memcpy(p, to11, strlen(to11));
	if ((p = strstr(g_lo_tmpl, from264)))
		memcpy(p, to264, strlen(to264));
}

/*@ TASKS #620 (W795) + W1023: what the in-process re-registration does to the LAN ports. Two rules, two templates:
 *  · the HOST LINK (LAN 0, ME 11 0x0101; OMCID-FIX(host link kept), W1022 20 / 53: every re-registration took the router's link
 *    1 -> 0 -> 1): the teardown leaves its port enabled and the build has nothing to switch on — NO LAN-port call that clears,
 *    disables or enables it, anywhere in the sequence;
 *  · ANOTHER port (LAN 1, ME 11 0x0102; stock2's teardown, kept there): W795's order — the teardown clears its port with the line
 *    still ON and the build enables it after the line is back on, NO LAN-port call inside the line-off window (the per-port
 *    handler's status update is gated on the line flag: an enable with the line off leaves the port's module deactivated). */
static void t_rereg_lan_order(void)
{
	static char base[32768];
	struct omcid_rr_ops ops = { NULL, lo_sleep, lo_now, NULL, lo_teardown, lo_build };
	struct omcid_rr_ops r654 = { NULL, lo_sleep, lo_now, lo_rebuild_in_window, NULL, NULL };
	struct omcid_rr_ops tdwin = { NULL, lo_sleep, lo_now, lo_teardown_in_window, NULL, lo_build };
	struct omcid_rr_res r;
	long n = lo_read_file("src/omcid/test/fixtures/mibs/data_1g_8q_us1280_ds512.ini", base, sizeof base);
	const char *on;
	char w654[64], wtd[64], wl1[64], whost[64];
	expect(n > 0, "lan order: the PPTP template fixture is readable (run from omci-utils-ng/)");
	if (n <= 0)
		return;

	/* LAN 1 — the detector first: each wrong order MUST show a LAN-port call inside the line-off window */
	lo_tmpl_uni(base, n, 0x0102);
	expect(lo_run(&r654, &r) && str_eq(omcid_rr_line_word(&r), "cycled"), "lan order: r654's order ran (LAN 1 template built)");
	expect(L.lan_off >= 2 && strchr(lo_window(), 'E') && strchr(lo_window(), 'C'),
	       "lan order: the detector SEES r654's order — ME 11 cleared and re-enabled LAN 1's port with the line off");
	strlcpy(w654, L.ev, sizeof w654);
	expect(lo_run(&tdwin, &r) && L.lan_off >= 1 && strchr(lo_window(), 'C') && !strchr(lo_window(), 'E'),
	       "lan order: the detector SEES a teardown inside the window (LAN 1's port cleared with the line off)");
	strlcpy(wtd, L.ev, sizeof wtd);
	/* LAN 1 — the shipped order */
	expect(lo_run(&ops, &r) && str_eq(omcid_rr_line_word(&r), "cycled") && r.build_rc == 0,
	       "lan order: the re-registration ran on the real teardown + build (cycled, built; LAN 1)");
	on = strchr(L.ev, 'N');
	expect(L.lpe >= 1 && on && strchr(on, 'E'),
	       "lan order (control): the real build DID switch LAN 1's port on — after the line came back on");
	expect(L.ev[0] == 'C' && strchr(L.ev, 'O') > L.ev,
	       "lan order: the real teardown cleared LAN 1's port with the line still on, before the switch-off");
	expect(L.lan_off == 0 && !lo_window()[0],
	       "lan order: NO LAN-port call between LINE_ENABLE_SET 0 and LINE_ENABLE_SET 1 (LAN 1)");
	strlcpy(wl1, L.ev, sizeof wl1);

	/* LAN 0 = the host link: never taken down */ /*@ W1023 */
	lo_tmpl_uni(base, n, 0x0101);
	expect(lo_run(&ops, &r) && str_eq(omcid_rr_line_word(&r), "cycled") && r.build_rc == 0,
	       "lan order: the re-registration ran on the host link's UNI (cycled, built)");
	strlcpy(whost, L.ev, sizeof whost);
	expect(!strchr(L.ev, 'C') && !strchr(L.ev, 'D') && L.lpe == 0 && L.st[0].uni_port_en == 1 && L.cfg[0].uni_port_en == 1,
	       "host link kept: no LAN-port call clears, disables or re-enables the host link's port; it stays enabled");
	expect(L.lan_off == 0 && !lo_window()[0], "host link kept: no LAN-port call inside the line-off window");
	expect(!strchr(L.ev, 'V'), "host link kept: the re-registration never makes the host link's GPE row invalid (W1042 F1: "
	       "lct0's rx froze for a moment)");
	SAY("    lan order (O line off, N on, C port cleared, E enabled): LAN 1 r654 %s · teardown in the window %s · shipped %s · "
	    "host link %s\n", w654, wtd, wl1, whost);
}
OMCID_UTEST(t_rereg_lan_order);

/*@ TASKS #666 — OMCID-FIX(mib build fallback), the MIB half (omcid_main.c start_fallback / rr_build: the daemon's part is
 * omcid_exec_diff.py --fallback on the real daemon): a template whose ONU-G line is refused (attribute 5 = 1, limit 0..0)
 * stops the build at that line with -7 before ME 11 exists — the host link's port is never enabled — and the fallback's
 * sequence, the failed build torn down and the MIB built again (omcid_rereg_teardown + omcid_rereg_build) from a template
 * that loads, has ME 11 switch its port on, with no ME of the failed build left behind. */
static void t_fallback_rebuild(void)
{
	static char good[32768];
	long n = lo_read_file("src/omcid/test/fixtures/mibs/data_1g_8q_us1280_ds512.ini", good, sizeof good);
	char *l, *e;
	u32 line = 1, lpe_bad;
	int rc;
	expect(n > 0, "mib build fallback: the PPTP template fixture is readable (run from omci-utils-ng/)");
	if (n <= 0)
		return;
	memcpy(g_lo_tmpl, good, (size_t)n + 1);
	g_lo_len = (u32)n;
	l = strstr(g_lo_tmpl, "\n256 0 ");
	for (const char *q = g_lo_tmpl; l && q <= l; q++)
		line += *q == '\n';
	/* attribute 5 of the ONU-G line: the 7th token */
	e = l ? l + 1 : NULL;
	for (int tok = 0; e && tok < 6; tok++) {
		e = strchr(e, ' ');
		while (e && *e == ' ')
			e++;
	}
	expect(e && *e == '0', "mib build fallback: the template's ONU-G attribute 5 found (0)");
	if (!e || *e != '0')
		return;
	*e = '1';
	memset(&L, 0, sizeof L);
	for (u32 i = 0; i < 8; i++) {
		L.cfg[i].index = i;
		L.cfg[i].mode = 15;
	}
	cap_ctx(&g_lo_ctx, &g_lo_mib, &g_lo_cap);
	g_lo_cap.fake = true;
	g_lo_ctx.dev_issue = lo_issue;
	omcid_run_defaults(&g_lo_ctx);
	g_lo_ctx.run.tmpl_load = lo_tmpl;
	rc = omcid_rereg_build(&g_lo_ctx, &g_lo_mib, NULL, NULL);
	lpe_bad = L.lpe;
	expect(rc == -7 && g_lo_res.err_line == line && !mib_me_find(&g_lo_mib, 11, 0x0101) && lpe_bad == 0,
	       "mib build fallback: the refused ONU-G line stops the build (-7 at its line) before ME 11: the port never enabled");
	memcpy(g_lo_tmpl, good, (size_t)n + 1);
	omcid_rereg_teardown(&g_lo_ctx, &g_lo_mib);
	expect(!mib_me_find(&g_lo_mib, 2, 0) && !mib_me_find(&g_lo_mib, 7, 0),
	       "mib build fallback: the teardown leaves no ME of the failed build");
	rc = omcid_rereg_build(&g_lo_ctx, &g_lo_mib, NULL, NULL);
	expect(rc == 0 && g_lo_res.err == 0 && mib_me_find(&g_lo_mib, 11, 0x0101) && mib_me_find(&g_lo_mib, 256, 0) &&
	       L.lpe >= 1 && L.st[0].uni_port_en == 1,
	       "mib build fallback: the rebuild from a template that loads creates ME 11, which enables the host link's port");
	omcid_rereg_teardown(&g_lo_ctx, &g_lo_mib);
}
OMCID_UTEST(t_fallback_rebuild);

/*@ --------------------------------------------------------------------- THE STATE A FRESH START HAS (TASKS #634, W802)
 * W801 D1: after an in-process re-registration every ME 309 / 65531 Create answered 1 — the ANI exception meter's RECORD (the
 * multicast group's) was emptied by the MIB build and only omci_api_start sets it, which returned at once with the line up.
 * The class (port_scoping/a4_specs/W802_634_rereg_state.md): what a fresh start establishes must be what a re-registration
 * (and a start that is not the boot's first) ends with. A driver model keeps what mod_onu keeps across omcid's life: the
 * line flag, the GPE meters (created / configured / deleted by index; a GET of a meter never created answers -5 — DATA,
 * the spare 2026-10-18: `onu gpemcg 65` errorcode=-5), the SCE constants (one 176-B store; every writer reads-modifies-
 * writes), the LL modules (a second enable answers -3009, the `onu gpellme` lesson). Each check compares the re-registered
 * daemon with a BOOT start of the same configuration on a fresh driver (the reference), never with a hand-written value. */
#include "omcid_qos.h"     /* struct gpe_meter_cfg, OMCID_SCE_CONSTANTS_WORDS */
#include "omcid_alarm.h"   /* omcid_notify_enable / _enabled: the processing switch */

#define SD_METERS 256u
static struct sdrv {
	struct cap cap;
	u32 line;
	bool ll_on;
	u32 sce[OMCID_SCE_CONSTANTS_WORDS];
	struct { bool used; struct gpe_meter_cfg c; } m[SD_METERS];
	u32 creates;
	bool notify_in_build;      /* omcid_notify_enabled() right after the build's MIB create */
} SD;

static int sd_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	u32 *w = (u32 *)data;
	switch (cmd) {
	case OMCID_IOC_ONU_LINE_ENABLE_GET: w[0] = SD.line; return 0;
	case OMCID_IOC_ONU_LINE_ENABLE_SET: SD.line = w[0] != 0; return 0;
	case OMCID_IOC_GPE_LL_MODULES_ENABLE:
		if (SD.ll_on)
			return -3009;
		SD.ll_on = true;
		return 0;
	case OMCID_IOC_GPE_CAPABILITY_GET:
		w[0] = 256; w[1] = 256; w[2] = 1; w[3] = 0; w[4] = 88; w[5] = 2594; w[6] = 4;
		return 0;
	case OMCID_IOC_ONU_PORTMAP_GET: {
		struct onu_portmap pm = { 4, { 0, 1, 2, 3 } };
		memcpy(data, &pm, sizeof pm);
		return 0;
	}
	case OMCID_IOC_GPE_SCE_CONSTANTS_GET: memcpy(data, SD.sce, sizeof SD.sce); return 0;
	case OMCID_IOC_GPE_SCE_CONSTANTS_SET: memcpy(SD.sce, data, sizeof SD.sce); return 0;
	case OMCID_IOC_GPE_METER_CREATE:
		for (u32 i = 64; i < SD_METERS; i++)     /* a recognisable index (the spare's was 66) */
			if (!SD.m[i].used) {
				memset(&SD.m[i], 0, sizeof SD.m[i]);
				SD.m[i].used = true;
				SD.m[i].c.index = i;
				SD.creates++;
				w[0] = i;
				return 0;
			}
		return -3011;
	case OMCID_IOC_GPE_METER_DELETE:
		if (w[0] >= SD_METERS || !SD.m[w[0]].used)
			return -5;
		SD.m[w[0]].used = false;
		return 0;
	case OMCID_IOC_GPE_METER_CFG_GET:
		if (w[0] >= SD_METERS || !SD.m[w[0]].used)
			return -5;
		memcpy(data, &SD.m[w[0]].c, sizeof SD.m[w[0]].c);
		return 0;
	case OMCID_IOC_GPE_METER_CFG_SET:
		if (w[0] >= SD_METERS || !SD.m[w[0]].used)
			return -5;
		memcpy(&SD.m[w[0]].c, data, sizeof SD.m[w[0]].c);
		return 0;
	default:
		if (data && size && ((cmd >> 29) & 2u) && cmd != OMCID_IOC_GPE_TABLE_ENTRY_GET && cmd != OMCID_IOC_GPE_GEM_PORT_GET)
			memset(data, 0, size);       /* any other read: zeros (cap_issue answers the table store) */
		return cap_issue(ctx, cmd, data, size);
	}
}

static u32 sd_meters(void)
{
	u32 n = 0;
	for (u32 i = 0; i < SD_METERS; i++)
		n += SD.m[i].used;
	return n;
}

/* a fresh driver; the daemon's process statics as a new process has them (the multicast record, the MCC, the core queue) */
static void sd_fresh(struct omci_ctx *ctx, struct mib *m)
{
	memset(&SD, 0, sizeof SD);
	SD.sce[4] = 1;   /* not zero: a word the start leaves alone must survive (vlan_unaware_l3_mc, mcc_init's) */
	cap_ctx(ctx, m, &SD.cap);
	SD.cap.fake = true;
	ctx->dev_issue = sd_issue;
	omcid_run_defaults(ctx);
	omci_api_mcast_reset();
	omci_mcc_reset();
	(void)omcid_core_session_drop();
	omcid_notify_enable(true);
}

/* a process's start: omcid_main.c's order (init, MIB create, omci_api_start, the multicast core); 0 or the failing rc */
static int sd_start(struct omci_ctx *ctx, struct mib *m, u32 omcc)
{
	struct omci_mcc_io io = { NULL, NULL, NULL };
	int rc;
	memset(&ctx->api, 0, sizeof ctx->api);
	omcid_omcc_set(ctx, omcc);
	omcid_notify_enable(false);
	rc = omci_api_init_seq(ctx);
	if (rc == 0)
		rc = mib_init_ex(ctx, m);
	if (rc == 0)
		rc = omci_api_start(ctx);
	if (rc == 0)
		rc = omci_mcc_init(ctx, &io);
	omcid_notify_enable(true);
	return rc;
}

static u8 sd_act(struct omci_ctx *ctx, struct mib *m, u8 action, u16 cls, u16 inst, const u8 *c, u32 clen)
{
	static u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	if (xfer(ctx, m, 0x0100, action, cls, inst, c, clen, rsp, &r) != 0)
		return 255;
	return r.content[0];
}

/* ME 309 Create, attrs 1-6, 10-13, 16 (26 B): IGMP version 2, the US IGMP rate given */
static u8 sd_mop(struct omci_ctx *ctx, struct mib *m, u16 inst, u32 rate)
{
	u8 c[26];
	memset(c, 0, sizeof c);
	c[0] = 2;
	set_be16(c + 3, 0x0064);
	c[6] = (u8)(rate >> 24); c[7] = (u8)(rate >> 16); c[8] = (u8)(rate >> 8); c[9] = (u8)rate;
	c[10] = 2;
	c[14] = 1; c[18] = 125; c[22] = 100;
	return sd_act(ctx, m, OMCI_ACT_CREATE, 309, inst, c, sizeof c);
}

/* the driver state a fresh start is compared on: the meters (count + every configuration), the SCE constants */
struct sd_snap { u32 n; struct gpe_meter_cfg c[SD_METERS]; bool used[SD_METERS]; u32 sce[OMCID_SCE_CONSTANTS_WORDS]; };
static void sd_take(struct sd_snap *s)
{
	memset(s, 0, sizeof *s);
	s->n = sd_meters();
	for (u32 i = 0; i < SD_METERS; i++) {
		s->used[i] = SD.m[i].used;
		if (SD.m[i].used)
			s->c[i] = SD.m[i].c;
	}
	memcpy(s->sce, SD.sce, sizeof s->sce);
}
static bool sd_same(const struct sd_snap *a, const struct sd_snap *b)
{
	return a->n == b->n && memcmp(a->used, b->used, sizeof a->used) == 0 && memcmp(a->c, b->c, sizeof a->c) == 0 &&
	       memcmp(a->sce, b->sce, sizeof a->sce) == 0;
}

static struct omci_ctx g_sd_ctx;
static struct mib g_sd_mib;
static u32 g_sd_omcc;
static void sd_apply(struct omci_ctx *ctx, void *u) { (void)u; omcid_omcc_set(ctx, g_sd_omcc); }
static void sd_teardown(void *u) { (void)u; omcid_rereg_teardown(&g_sd_ctx, &g_sd_mib); }
static int sd_build(void *u)
{
	int rc;
	(void)u;
	rc = omcid_rereg_build(&g_sd_ctx, &g_sd_mib, sd_apply, NULL);
	SD.notify_in_build = omcid_notify_enabled();
	return rc;
}
static void sd_sleep(void *u, u32 ms) { (void)u; (void)ms; }
static u64 sd_now(void *u) { (void)u; return 0; }

static void t_rereg_state(void)
{
	static struct sd_snap fresh, fresh_a2, after, crash;
	struct omcid_rr_ops ops = { NULL, sd_sleep, sd_now, NULL, sd_teardown, sd_build };
	struct omcid_rr_res r;
	u32 idx = 0, idx0 = 0;
	u8 rc309;

	/* THE REFERENCES: a boot's first omcid (line not enabled) on a fresh driver, at OMCC 0xA2 and at 0xA0 */
	sd_fresh(&g_sd_ctx, &g_sd_mib);
	expect(sd_start(&g_sd_ctx, &g_sd_mib, 0xA2) == 0 && SD.line == 1 && sd_meters() == 1, "rereg state: boot start at 0xA2");
	sd_take(&fresh_a2);
	sd_fresh(&g_sd_ctx, &g_sd_mib);
	expect(sd_start(&g_sd_ctx, &g_sd_mib, 0xA0) == 0 && SD.line == 1 && sd_meters() == 1 &&
	       omci_api_ani_exception_meter_avail(&idx0), "rereg state: boot start at 0xA0 — the line on, ONE meter, recorded");
	sd_take(&fresh);
	expect(fresh.sce[24] == 1 && fresh_a2.sce[24] == 0 && fresh.sce[16] == 1 && fresh.sce[15] == idx0,
	       "rereg state: the references differ where the OMCC decides (common_ip_handling_en 1 at 0xA0, 0 at 0xA2)");
	rc309 = sd_mop(&g_sd_ctx, &g_sd_mib, 1, 200);
	expect(rc309 == OMCI_MR_OK, "rereg state: a boot start answers Create 309 with 0");
	expect(SD.m[idx0].c.cir == 110u * 8000u, "rereg state: the 309's IGMP rate raised the meter (provisioned state)");

	/* THE RE-REGISTRATION (OMCC 0xA0 -> 0xA2, a re-registration key): the driver it meets is the provisioned one */
	g_sd_omcc = 0xA2;
	{
		u8 f[48];
		int n = mk_req(f, 0x0200, OMCI_ACT_GET, 2, 0, NULL, 0);
		omcid_notify_enable(false);                       /* `pe 0`: a frame of the session being ended waits */
		expect(n > 0 && omcid_core_rx(&g_sd_ctx, &g_sd_mib, f, (u32)n, NULL, NULL) == 0 && omcid_core_queued() == 1,
		       "rereg state: a frame held by `pe 0`");
	}
	omcid_rereg_run(&g_sd_ctx, NULL, &ops, &r);
	expect(str_eq(omcid_rr_line_word(&r), "cycled") && r.build_rc == 0 && r.start_rc == 0,
	       "rereg state: cycled, built, the start-up's last steps returned 0");
	expect(omcid_core_queued() == 0 && r.dropped == 1, "rereg state: the ended session's `pe 0` frame dropped (step 4)");
	expect(!SD.notify_in_build && !omcid_notify_enabled(),
	       "rereg state: notifications stay off through the build (the MIB create does not switch them on), then as before");
	omcid_notify_enable(true);
	sd_take(&after);
	expect(SD.creates == 1 && sd_meters() == 1, "rereg state: no second ANI exception meter (the boot's is adopted)");
	expect(omci_api_ani_exception_meter_avail(&idx) && idx == idx0, "rereg state: the meter's record re-established");
	expect(sd_same(&after, &fresh_a2), "rereg state: the meters + SCE constants == a boot start's at the new OMCC");
	expect(sd_mop(&g_sd_ctx, &g_sd_mib, 1, 200) == rc309, "rereg state: Create 309 after the re-registration answers as at a boot start");

	/* A RESPAWN (the previous omcid died with the meter raised, no teardown) — a start that is not the boot's first: the
	 * line already on (omio_start_cycle), the driver as the dead process left it, a new process's statics */
	expect(SD.m[idx0].c.cir == 110u * 8000u, "rereg state: the meter raised again before the crash");
	omci_api_mcast_reset();
	omci_mcc_reset();
	expect(sd_start(&g_sd_ctx, &g_sd_mib, 0xA2) == 0 && SD.creates == 1, "rereg state: respawn start (line on), no new meter");
	sd_take(&crash);
	expect(sd_same(&crash, &fresh_a2), "rereg state: respawn — the meter re-configured as the create does (a boot start's)");
	expect(sd_mop(&g_sd_ctx, &g_sd_mib, 1, 200) == rc309, "rereg state: respawn — Create 309 answers as at a boot start");

	/* THE FALLBACK: the line on, no meter recorded in the driver (the boot's omcid died before its meter step) */
	sd_fresh(&g_sd_ctx, &g_sd_mib);
	SD.line = 1;
	SD.ll_on = true;
	expect(sd_start(&g_sd_ctx, &g_sd_mib, 0xA0) == 0 && SD.creates == 1 && omci_api_ani_exception_meter_avail(&idx) &&
	       SD.sce[16] == 1 && SD.sce[15] == idx, "rereg state: no meter in the driver -> the fresh start's create");
	expect(sd_mop(&g_sd_ctx, &g_sd_mib, 1, 200) == rc309, "rereg state: ... and Create 309 answers as at a boot start");
}
OMCID_UTEST(t_rereg_state);
