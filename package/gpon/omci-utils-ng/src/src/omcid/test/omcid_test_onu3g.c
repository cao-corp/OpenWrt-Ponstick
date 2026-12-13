/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_onu3g.c — TASKS #664 (W936, port_scoping/a4_specs/W936_664_onu3g_oem_answer.md): a Nokia/ALCL OLT reads ONU3-G
 * (ME 441) attribute 2 after every software-image read. The operator's own ONT (CIG's 3FE49717AOCK38, the image that OLT pushes)
 * refuses it: its receive path (MecMgr 0x4c84fc) finds no MIB table for the class (MIB_GetTableIndexByClassId = 0), names 441 only
 * to keep the refusal out of its flash log (@0x4c87ac), and answers omci_ResponseMsg(msg, 4, 1): the 32 content bytes zeroed, byte
 * 0 = 4 (unknown ME), AK set, AR clear; the sender frames it as a 48-byte baseline message, trailer 0x00000028 + the CRC
 * (W936 §2). Our answer must be THAT frame, byte for byte — built here independently of omcid's codec (the CRC included).
 *
 *   t_persona_onu3g_oem       always: one Get 441 inst 0 mask 0x4000 through msg_handle on the PPTP template's daemon MIB
 *   t_persona_onu3g W1303: ME 441 as a PERSONA CAPABILITY — registered only while the persona in force states the class (the
 *                     G-010G-D: Nokia's own omciMgr has it; the owner's row persona_class 441=present), answering as omciMgr
 *                     answers (omcid_me_onu3g.c: its values, the Get / Set rules, the table mask quirk, the empty AVC, the upload
 *                     of attribute 2 alone, the restart reason from our boot facts, its loss after an OLT MIB reset)
 *   t_onu3g_recorded  with OMCID_ONU3G_RECORDINGS=<trace>[:<trace>…] (make test-omcid-onu3g): every Get of class 441 in sudo's
 *                     recorded session, with its own TCI / instance / mask; the recording's answers must be 4 + mask 0 (what
 *                     the trace decodes) and ours the OEM frame
 */
#include "omcid_test.h"
#include "omcid_onu3g.h"
#include "omcid_alarm.h"
#include "omcid_ubusapi.h"
#include "omcid_olt.h"      /* the kept OLT, the modes */ /*@ W1344 */
#include "omcid_config.h"   /* the by-name build (the resolved configuration) */ /*@ W1334 part M34 */
#include "../../common/omng_prof_rows.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ONU3G_CLASS 441u

/* ITU-T I.363.5 CRC-32 (AAL5: poly 0x04C11DB7 MSB-first, init and final XOR 0xFFFFFFFF), written here so the expected frame
 * does not come from the codec under test */
static u32 crc_aal5_ref(const u8 *p, u32 n)
{
	u32 c = 0xffffffffu;
	for (u32 i = 0; i < n; i++) {
		c ^= (u32)p[i] << 24;
		for (int b = 0; b < 8; b++)
			c = (c & 0x80000000u) ? (c << 1) ^ 0x04c11db7u : c << 1;
	}
	return ~c;
}

/* the OEM ONT's answer to a baseline request it does not know the class of */ /*@ W936 §2 */
static void oem_unknown_me(u8 *f, u16 tci, u8 action, u16 cls, u16 inst)
{
	u32 crc;
	memset(f, 0, OMCI_BASELINE_LEN);
	f[0] = (u8)(tci >> 8);
	f[1] = (u8)tci;
	f[2] = (u8)(0x20u | action);          /* AK set, AR / DB clear */
	f[3] = 0x0a;                          /* baseline device id */
	f[4] = (u8)(cls >> 8);
	f[5] = (u8)cls;
	f[6] = (u8)(inst >> 8);
	f[7] = (u8)inst;
	f[8] = 4;                             /* result: unknown ME; content bytes 9..39 (attribute mask included) zero */
	f[43] = 0x28;                         /* trailer: CPCS-UU 0, CPI 0, length 0x0028 */
	crc = crc_aal5_ref(f, OMCI_BASELINE_LEN - 4);
	f[44] = (u8)(crc >> 24);
	f[45] = (u8)(crc >> 16);
	f[46] = (u8)(crc >> 8);
	f[47] = (u8)crc;
}

/* our answer to Get <cls> <inst> <mask> with this TCI, in the daemon environment; its length, or <= 0 = no answer */
static int ours_get(u16 tci, u16 cls, u16 inst, u16 mask, u8 *rsp, u32 cap)
{
	u8 req[OMCI_BASELINE_LEN], c[2];
	c[0] = (u8)(mask >> 8);
	c[1] = (u8)mask;
	if (mk_req(req, tci, OMCI_ACT_GET, cls, inst, c, 2) != OMCI_BASELINE_LEN)
		return -1;
	return msg_handle(omcid_test_cli_ctx(), omcid_test_cli_mib(), req, OMCI_BASELINE_LEN, rsp, cap);
}

static bool same_as_oem(u16 tci, u16 inst, u16 mask)
{
	u8 rsp[OMCI_FRAME_MAX], want[OMCI_BASELINE_LEN];
	int n = ours_get(tci, ONU3G_CLASS, inst, mask, rsp, sizeof rsp);
	oem_unknown_me(want, tci, OMCI_ACT_GET, ONU3G_CLASS, inst);
	return n == OMCI_BASELINE_LEN && memcmp(rsp, want, OMCI_BASELINE_LEN) == 0;
}

static void t_persona_onu3g_oem(void)
{
	static const u8 kat[] = "123456789";
	u8 req[OMCI_BASELINE_LEN], c[2] = { 0x40, 0x00 };
	/* the reference CRC: its known answer (CRC-32/BZIP2 = the AAL5 CRC, check value 0xFC891918), and it agrees with the MIC the
	 * request builder writes (two implementations, one result) */
	expect(crc_aal5_ref(kat, 9) == 0xfc891918u, "onu3g: the reference AAL5 CRC gives its known answer");
	expect(mk_req(req, 0x559e, OMCI_ACT_GET, ONU3G_CLASS, 0, c, 2) == OMCI_BASELINE_LEN &&
	       get_be32(req + 44) == crc_aal5_ref(req, 44), "onu3g: the reference CRC = the codec's MIC on a request");
	if (!omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini")) {
		expect(0, "onu3g: the PPTP template's daemon MIB builds");
		return;
	}
	expect(mib_class_lookup(omcid_test_cli_mib(), ONU3G_CLASS) == NULL,
	       "onu3g: ME 441 is no class of omcid's MIB (no shipped model class, every shipped virtual off)");
	expect(same_as_oem(0x559e, 0, 0x4000),
	       "onu3g: Get 441 inst 0 mask 0x4000 -> the OEM ONT's frame (result 4 unknown ME, mask 0, every content byte 0)");
	/* the same refusal for the other TCI priority and every attribute the OLT could ask (CIG answers before reading the mask) */
	expect(same_as_oem(0x8001, 0, 0x4000) && same_as_oem(0x0001, 0, 0xffc0) && same_as_oem(0x0002, 1, 0x8000),
	       "onu3g: Get 441, any TCI / mask / instance -> the OEM ONT's frame");
	omcid_test_cli_env_end();
}
OMCID_UTEST(t_persona_onu3g_oem);

/*@ ------------------------------------------------------------------------------------- W1303: ME 441, the capability */
static struct omcid_onu3g_boot g_fake_boot;
static bool fake_boot(struct omci_ctx *ctx, struct omcid_onu3g_boot *b)
{
	(void)ctx;
	*b = g_fake_boot;
	return true;
}

static struct { u32 n; u8 f[4][OMCI_FRAME_MAX]; u32 len[4]; } g_nc;
static int nc_hook(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	(void)ctx;
	if (g_nc.n < 4 && len <= OMCI_FRAME_MAX) {
		memcpy(g_nc.f[g_nc.n], frame, len);
		g_nc.len[g_nc.n] = len;
	}
	g_nc.n++;
	return 0;
}

/* an OLT request on the daemon MIB; the answer's content (r->content: result first) */
static int olt_req_at(u8 action, u16 cls, u16 inst, u16 mask, const u8 *vals, u32 nv, u8 *content)
{
	u8 req[OMCI_BASELINE_LEN], c[32], rsp[OMCI_FRAME_MAX];
	int n;
	memset(c, 0, sizeof c);
	c[0] = (u8)(mask >> 8);
	c[1] = (u8)mask;
	if (nv)
		memcpy(c + 2, vals, nv);
	if (mk_req(req, 0x1234, action, cls, inst, c, action == OMCI_ACT_MIB_RESET ? 0 : 2 + nv) != OMCI_BASELINE_LEN)
		return -1;
	{
		u8 org = omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);   /* an OLT frame (the answer rules read it) */
		n = msg_handle(omcid_test_cli_ctx(), omcid_test_cli_mib(), req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
		(void)omcid_mib_origin(omcid_test_cli_mib(), org);
	}
	if (n == OMCI_BASELINE_LEN)
		memcpy(content, rsp + 8, OMCI_BASELINE_CONTENT);
	return n;
}

/*@ W1344: the OLT changes — this session's OLT-G row, the OLT-G update's call (the kept record), then a MIB build of the CLI's
 * MIB (the modes are fixed on the record there) */
static void onu3g_olt(const char *vendor, const u8 *version)
{
	struct mib *m = omcid_test_cli_mib();
	u8 org = omcid_mib_origin(m, OMCID_ORIGIN_OLT);
	omcid_test_olt_row(m, vendor, version);
	omcid_olt_set(m);
	(void)mib_reset_ex(omcid_test_cli_ctx(), m, true);
	(void)omcid_mib_origin(m, org);
}

static int olt_req(u8 action, u16 cls, u16 mask, const u8 *vals, u32 nv, u8 *content)
{
	return olt_req_at(action, cls, 0, mask, vals, nv, content);
}

static bool zero_after(const u8 *c, u32 from)
{
	for (u32 i = from; i < OMCI_BASELINE_CONTENT; i++)
		if (c[i])
			return false;
	return true;
}

static void t_persona_onu3g(void)
{
	static const char log2[] = "x\n[  1.0] omci-ng: reboot requested by monitor: not O5\n[  9.0] omci-ng: reboot requested by omcid: the "
				   "OLT sent an OMCI reboot command\n";
	const struct omcid_persona *gd = omcid_persona_find("g010g_d"), *gr = omcid_persona_find("g010g_r");
	char who[24];
	u32 v = 0;
	u8 c[OMCI_BASELINE_CONTENT];
	struct omcid_onu3g_boot b;

	/* the pure half: the readers of the boot facts, and the facts -> Nokia's codes */ /*@ W1303 §3 */
	expect(omcid_boot_parse_reg("errorcode=0 form=32 value=0x4 ", &v) && v == 4 &&
	       !omcid_boot_parse_reg("errorcode=-1 form=32 value=0x4 ", &v) && !omcid_boot_parse_reg("errorcode=0 nothing", &v),
	       "onu3g boot: the onurg reply's value (an error or no value: none)");
	expect(omcid_boot_parse_who(log2, (u32)strlen(log2), who, sizeof who) && str_eq(who, "omcid") &&
	       !omcid_boot_parse_who("no line here", 12, who, sizeof who) && !who[0],
	       "onu3g boot: the LAST requester of the previous boot's log (omcid after the monitor); none without the line");
	expect(omcid_boot_parse_panic("....Kernel panic - not syncing", 30) && omcid_boot_parse_panic("Oops[#1]", 8) &&
	       !omcid_boot_parse_panic("clean shutdown", 14), "onu3g boot: the previous boot's console ended in a panic / an oops");
	{
		/* an oops the system lived through, then a reboot asked for: the request is the reason (never 8) */ /*@ W1310 */
		static const char lived[] = "Oops[#1] ...\nomci-ng: reboot requested by luci: x\n";
		static const char died[] = "omci-ng: reboot requested by luci: x\n... Kernel panic - not syncing\n";
		static const char said[] = "omci-ng: reboot requested by luci: after an Oops on the bench\nreboot: Restarting system\n";
		expect(!omcid_boot_parse_panic(lived, (u32)sizeof lived - 1u) && omcid_boot_parse_panic(died, (u32)sizeof died - 1u) &&
		       !omcid_boot_parse_panic(said, (u32)sizeof said - 1u),
		       "onu3g boot: a panic counts only after the last requested reboot of that console (its reason text never)");
	}
	memset(&b, 0, sizeof b);
	expect(omcid_onu3g_code(&b) == 0, "onu3g code: nothing known -> 0 (Nokia's unknown)");
	b.uboot = OMCID_BOOT_POWER_ON;
	expect(omcid_onu3g_code(&b) == 2, "onu3g code: a power-on -> 2 (powerdown)");
	b.uboot = OMCID_BOOT_WATCHDOG;
	expect(omcid_onu3g_code(&b) == 8, "onu3g code: a watchdog reset -> 8");
	b.uboot = OMCID_BOOT_SOFTWARE;
	expect(omcid_onu3g_code(&b) == 9, "onu3g code: a software reboot nothing of ours asked for -> 9 (a command)");
	strlcpy(b.who, "omcid", sizeof b.who);
	expect(omcid_onu3g_code(&b) == 1, "onu3g code: our reboot for the OLT's command (omcid) -> 1 (omciMgr in the trace)");
	strlcpy(b.who, "luci", sizeof b.who);
	expect(omcid_onu3g_code(&b) == 9, "onu3g code: any other requester of ours -> 9");
	b.panic = true;
	expect(omcid_onu3g_code(&b) == 8, "onu3g code: a panic record wins -> 8");
	memset(&b, 0, sizeof b);
	b.uboot = OMCID_BOOT_RST_PIN;
	expect(omcid_onu3g_code(&b) == 0, "onu3g code: a reset-pin reset (no Nokia word) -> 0");

	expect(gd && gr, "onu3g: the library holds the G-010G-D and the G-010G-R");
	if (!gd || !gr)
		return;
	memset(&g_fake_boot, 0, sizeof g_fake_boot);
	g_fake_boot.uboot = OMCID_BOOT_SOFTWARE;
	strlcpy(g_fake_boot.who, "omcid", sizeof g_fake_boot.who);
	omcid_onu3g_boot_source(fake_boot);

	/*@ the G-010G-R (CIG's MecMgr: no table of 441) keeps answering 4, as its firmware does — its daemon MIB built as a unit
	 * builds it BY NAME (omcid_test_cli_env_byname, W1334 part M34): its own text with its rows, and the module template an
	 * owner names (gpon.onu.mib_file — this check's template before part M5 (2b), now reached the way a unit reaches it: the
	 * model's shape not in force there) */
	{
		static struct omcid_cfg gc;
		static const char *const BY[2][5] = {
			{ "gpon.onu.persona", "g010g_r", NULL },
			{ "gpon.onu.persona", "g010g_r", "gpon.onu.mib_file", "data_1g_8q_us1280_ds512.ini", NULL } };
		for (u32 k = 0; k < 2u; k++) {
			bool ok = omcid_test_cli_env_byname(&gc, BY[k], NULL) && gc.prof.base == omcid_library_attach(gr, NULL, 0) &&
				  gc.tmpl_src == (k ? OMCID_SRC_UCI : OMCID_SRC_PERSONA);
			expect(ok && !mib_class_lookup(omcid_test_cli_mib(), ONU3G_CLASS) &&
			       olt_req(OMCI_ACT_GET, ONU3G_CLASS, 0x4000, NULL, 0, c) > 0 && c[0] == OMCI_MR_UNKNOWN_ME,
			       k ? "onu3g: under the G-010G-R on a module template the owner names, the class is not registered: Get -> 4" :
				   "onu3g: under the G-010G-R by name (its own text) the class is not registered: Get -> 4");
			omcid_test_cli_env_byname_end();
		}
	}

	/* the G-010G-D: registered, one instance 0, omciMgr's answers */
	omcid_test_persona_set(gd);
	if (!omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini")) {
		expect(0, "onu3g: the daemon MIB builds under the G-010G-D");
		omcid_test_persona_set(NULL);
		omcid_onu3g_boot_source(NULL);
		return;
	}
	expect(mib_class_lookup(omcid_test_cli_mib(), ONU3G_CLASS) && mib_me_find(omcid_test_cli_mib(), ONU3G_CLASS, 0),
	       "onu3g: under the G-010G-D the class is registered and its instance 0 created at the MIB build");
	expect(olt_req(OMCI_ACT_GET, ONU3G_CLASS, 0x4000, NULL, 0, c) > 0 && c[0] == 0 && get_be16(c + 1) == 0x4000 && c[3] == 1,
	       "onu3g: Get attribute 2 -> 0, mask 0x4000, the restart reason 1 (our reboot for the OLT's command)");
	expect(olt_req(OMCI_ACT_GET, ONU3G_CLASS, 0xf800, NULL, 0, c) > 0 && c[0] == 0 && get_be16(c + 1) == 0xf800 && c[3] == 0 &&
	       c[4] == 1 && get_be16(c + 5) == 10 && get_be16(c + 7) == 0 && get_be16(c + 9) == 0,
	       "onu3g: Get attributes 1-5 -> flash 0, reason 1, total 10, valid 0, next 0 (set_to_default 0x2cd94; the stub refresh)");
	expect(olt_req(OMCI_ACT_GET, ONU3G_CLASS, 0x0200, NULL, 0, c) > 0 && c[0] == OMCI_MR_PARAM_ERR &&
	       olt_req(OMCI_ACT_GET, ONU3G_CLASS, 0xc080, NULL, 0, c) > 0 && c[0] == OMCI_MR_PARAM_ERR && get_be16(c + 1) == 0,
	       "onu3g: a Get naming a write-only attribute (7 or 9) -> 3 for the whole message");
	expect(olt_req(OMCI_ACT_GET, ONU3G_CLASS, 0x0400, NULL, 0, c) > 0 && c[0] == 0 && get_be16(c + 1) == 0 &&
	       get_be32(c + 3) == 0, "onu3g: Get of the snapshot table alone -> 0, mask 0x0000 (Nokia's echo), size 0");
	expect(olt_req(OMCI_ACT_GET, ONU3G_CLASS, 0x0100, NULL, 0, c) > 0 && c[0] == 0 && get_be16(c + 1) == 0x0100 &&
	       get_be32(c + 3) == 0, "onu3g: Get of the most recent snapshot alone -> 0, mask 0x0100, size 0");
	expect(olt_req(OMCI_ACT_GET, ONU3G_CLASS, 0x0500, NULL, 0, c) > 0 && c[0] == OMCI_MR_PARAM_ERR,
	       "onu3g: Get of both tables -> 3");
	expect(olt_req(OMCI_ACT_GET, ONU3G_CLASS, 0x8400, NULL, 0, c) > 0 && c[0] == 0 && get_be16(c + 1) == 0x8400 && c[3] == 0 &&
	       get_be32(c + 4) == 0, "onu3g: Get of a table beside a scalar -> both in the mask, the table 4 zero bytes");
	expect(olt_req(OMCI_ACT_GET, ONU3G_CLASS, 0x4040, NULL, 0, c) > 0 && c[0] == OMCI_MR_PARAM_ERR && get_be16(c + 1) == 0,
	       "onu3g: Get naming attribute 10 (past the class's nine) -> the stack's rule, Nokia's 3 (get_undefined_attr_3)");
	{
		u8 one = 1;
		g_nc.n = 0;
		omcid_notify_hook_set(nc_hook);
		omcid_notify_enable(true);
		expect(olt_req(OMCI_ACT_SET, ONU3G_CLASS, 0x8000, &one, 1, c) > 0 && c[0] == OMCI_MR_PARAM_ERR,
		       "onu3g: Set of a read-only attribute -> 3 (the parser's writable mask)");
		expect(olt_req(OMCI_ACT_SET, ONU3G_CLASS, 0x0200, &one, 1, c) > 0 && c[0] == 0 && g_nc.n == 0,
		       "onu3g: Set snap action -> 0, no AVC");
		expect(olt_req(OMCI_ACT_SET, ONU3G_CLASS, 0x0080, &one, 1, c) > 0 && c[0] == 0 && g_nc.n == 1 &&
		       g_nc.f[0][2] == 17 && get_be16(g_nc.f[0] + 4) == ONU3G_CLASS && get_be16(g_nc.f[0] + 6) == 0 &&
		       get_be16(g_nc.f[0] + 8) == 0, "onu3g: Set reset action -> 0, then an AVC of 441 instance 0 with mask 0");
		omcid_notify_hook_set(NULL);
	}
	/* the parser's message-level answers, before the instance (the descriptor: set-by-create 0, deletable 0, writable
	 * 0x0280), and the Get next of an always-empty table */ /*@ W1310 */
	expect(olt_req_at(OMCI_ACT_CREATE, ONU3G_CLASS, 0, 0, NULL, 0, c) > 0 && c[0] == OMCI_MR_NOT_SUPPORTED &&
	       olt_req_at(OMCI_ACT_CREATE, ONU3G_CLASS, 1, 0, NULL, 0, c) > 0 && c[0] == OMCI_MR_NOT_SUPPORTED &&
	       !mib_me_find(omcid_test_cli_mib(), ONU3G_CLASS, 1),
	       "onu3g: a Create of instance 0 or 1 -> 2 (no set-by-create attribute), nothing created or stored");
	expect(olt_req_at(OMCI_ACT_DELETE, ONU3G_CLASS, 1, 0, NULL, 0, c) > 0 && c[0] == OMCI_MR_NOT_SUPPORTED &&
	       olt_req_at(OMCI_ACT_DELETE, ONU3G_CLASS, 0, 0, NULL, 0, c) > 0 && c[0] == OMCI_MR_NOT_SUPPORTED &&
	       mib_me_find(omcid_test_cli_mib(), ONU3G_CLASS, 0), "onu3g: a Delete of any instance -> 2 (not deletable)");
	{
		u8 one = 1, tb[4] = { 0, 0, 0, 0 };
		expect(olt_req_at(OMCI_ACT_SET, ONU3G_CLASS, 1, 0x8000, &one, 1, c) > 0 && c[0] == OMCI_MR_PARAM_ERR,
		       "onu3g: a Set of a read-only attribute of an absent instance -> 3 (the mask is checked first)");
		expect(olt_req(OMCI_ACT_SET_TABLE, ONU3G_CLASS, 0x0400, tb, 4, c) > 0 && c[0] == OMCI_MR_PARAM_ERR,
		       "onu3g: a Set table of attribute 6 -> 3 (type 29 takes the Set check)");
		expect(olt_req(OMCI_ACT_GET_NEXT, ONU3G_CLASS, 0x0400, tb, 2, c) > 0 && c[0] == OMCI_MR_PARAM_ERR && zero_after(c, 1),
		       "onu3g: a Get next of a table -> 3, every other byte 0 (nothing latched: both tables are always empty)");
		/* the G-010G-D is provisional now, so its rows are never held as on a
		 * model the identity chose — they are the instance set (closed): an absent instance's Get past the parser's checks is
		 * its policy's 5 (absent_instance_5) */ /*@ W1342 (W1334 step 2, W1333 M2); W1439 part RG */
		expect(olt_req_at(OMCI_ACT_GET, ONU3G_CLASS, 1, 0x0000, NULL, 0, c) > 0 && c[0] == OMCI_MR_PARAM_ERR &&
		       olt_req_at(OMCI_ACT_GET, ONU3G_CLASS, 1, 0x0500, NULL, 0, c) > 0 && c[0] == OMCI_MR_PARAM_ERR &&
		       olt_req_at(OMCI_ACT_GET, ONU3G_CLASS, 1, 0x4040, NULL, 0, c) > 0 && c[0] == OMCI_MR_PARAM_ERR &&
		       olt_req_at(OMCI_ACT_GET, ONU3G_CLASS, 1, 0x4000, NULL, 0, c) > 0 && c[0] == OMCI_MR_UNKNOWN_ME_INST,
		       "onu3g: a Get of an absent instance — mask 0, both tables or a bit past 9 -> 3 (the parser first), else 5 (the "
		       "provisional G-010G-D's own rows are the closed instance set)");
	}
	{
		/* a Set with mask 0 succeeds and counts in the MIB data sync (the parser forwards it) */ /*@ W1310 */
		u8 s0 = omcid_test_cli_mib()->mib_data_sync;
		expect(olt_req(OMCI_ACT_SET, ONU3G_CLASS, 0x0000, NULL, 0, c) > 0 && c[0] == 0 &&
		       omcid_test_cli_mib()->mib_data_sync != s0,
		       "onu3g: a Set with mask 0 -> 0, counted in the MIB data sync (Nokia's dispatcher counts it)");
	}
	{
		/* the upload: attribute 2 alone (latch_mib 0x2cde8) — the class fact's not_uploaded, from the OEM table */
		struct mib *m = omcid_test_cli_mib();
		const struct mib_copy_entry *e;
		u32 seen = 0, mask = 0;
		expect(mib_copy_ex(omcid_test_cli_ctx(), m) == 0, "onu3g: the upload snapshot builds");
		for (u32 i = 0; (e = mib_copy_at(m, i)) != NULL; i++)
			if (e->class_id == ONU3G_CLASS) {
				seen++;
				mask |= e->attr_mask;
			}
		expect(seen == 1 && mask == 0x4000, "onu3g: the upload carries ME 441 once, attribute 2 alone");
	}
	/* the G-010G-D's MODE is the OLT it KEPT (its parser's OLT-to-table context, /configs/oltInfo), fixed at each MIB
	 * build. A Dasan OLT: Nokia's table for it has no 441 — answered 4 in that mode */ /*@ W1344; W1303 §4b */
	onu3g_olt("DSNW", (const u8 *)"\0\0\0\0\0\0\0\0\0\0\0\0\0\0");
	expect(olt_req(OMCI_ACT_GET, ONU3G_CLASS, 0x4000, NULL, 0, c) > 0 && c[0] == OMCI_MR_UNKNOWN_ME,
	       "onu3g: on a Dasan OLT (kept) the class is the stock ONT's in no table there: 4");
	/* Nokia's OLT type is bytes 4-5 of its version: type 2 -> the T2 table, which alone has ME 456; type 3 -> T0 */ /*@ W1303 §4b */
	onu3g_olt("ALCL", (const u8 *)"\x06\x04\x00\x00\x00\x02\0\0\0\0\0\0\0\0");
	expect(omcid_persona_known(456) && omcid_persona_known(ONU3G_CLASS),
	       "onu3g: an ALCL OLT of type 2 (version bytes 4-5) -> Nokia's T2 table: ME 456 and ME 441 the stock ONT's");
	onu3g_olt("ALCL", (const u8 *)"\x00\x02\x00\x00\x00\x03\0\0\0\0\0\0\0\0");
	expect(!omcid_persona_known(456) && omcid_persona_known(ONU3G_CLASS),
	       "onu3g: an ALCL OLT of type 3 -> T0: no ME 456 (its first bytes 00 02 are not the type)");
	omcid_olt_reset();   /* (no OLT kept: the build below fixes the last mode, T0) */
	/* after a successful Set, an OLT MIB reset runs set_to_default: the restart reason reads 0 until the daemon restarts */
	{
		struct mib *m = omcid_test_cli_mib();
		u8 org = omcid_mib_origin(m, OMCID_ORIGIN_OLT);
		(void)mib_reset_ex(omcid_test_cli_ctx(), m, true);
		(void)omcid_mib_origin(m, org);
	}
	expect(olt_req(OMCI_ACT_GET, ONU3G_CLASS, 0x4000, NULL, 0, c) > 0 && c[0] == 0 && c[3] == 0,
	       "onu3g: after the Set, an OLT MIB reset -> attribute 2 reads 0 (the reason is read only at construction)");
	omcid_test_cli_env_end();

	/* the owner's row on a persona with no class set: the capability registers (the G-010G-D's answers, G.988's upload) */
	omcid_onu3g_boot_source(fake_boot);
	omcid_test_persona_set(NULL);
	omcid_test_rows_set(OMNG_PROW_CLASS, "441=present");
	if (omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini")) {
		expect(mib_class_lookup(omcid_test_cli_mib(), ONU3G_CLASS) &&
		       olt_req(OMCI_ACT_GET, ONU3G_CLASS, 0x4000, NULL, 0, c) > 0 && c[0] == 0 && c[3] == 1,
		       "onu3g: persona_class 441=present -> registered, Get attribute 2 -> the restart reason");
		omcid_test_cli_env_end();
	}
	omcid_test_rows_set(OMNG_PROW_CLASS, NULL);
	if (omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini")) {
		expect(!mib_class_lookup(omcid_test_cli_mib(), ONU3G_CLASS), "onu3g: no persona, no row -> not registered");
		omcid_test_cli_env_end();
	}
	omcid_onu3g_boot_source(NULL);
}
OMCID_UTEST(t_persona_onu3g);

/* "#N t=..s down OLT>ONU tci=0xTTTT Get request class 441 inst 0xIIII mask 0xMMMM" and its "up ... Get response class 441 inst
 * 0xIIII result R (...) mask 0xMMMM" (omci_trace's text; the scrubbed copy keeps these fields) */
static void t_onu3g_recorded(void)
{
	const char *list = getenv("OMCID_ONU3G_RECORDINGS");
	char paths[4096], *save = NULL, nm[512];
	if (!list || !*list)
		return;
	strlcpy(paths, list, sizeof paths);
	SAY("onu3g recorded | trace | Get 441 requests | answered (recording) | recorded 4 + mask 0 | ours = the OEM frame\n");
	for (char *p = strtok_r(paths, ":", &save); p; p = strtok_r(NULL, ":", &save)) {
		const char *base = strrchr(p, '/') ? strrchr(p, '/') + 1 : p;
		FILE *f = fopen(p, "r");
		char line[1024];
		static struct { u16 tci, inst, mask; bool answered, rec_ok; } q[4096];
		u32 nq = 0, answered = 0, rec_ok = 0, ours_ok = 0, overflow = 0;
		bool envok;
		snprintf(nm, sizeof nm, "onu3g recorded: %s opens", base);
		expect(f != NULL, nm);
		if (!f)
			continue;
		while (fgets(line, sizeof line, f)) {
			unsigned tci, cls, inst, mask, res;
			const char *t = strstr(line, " tci=0x");
			if (!t)
				continue;
			if (strstr(line, " down OLT>ONU ") &&
			    sscanf(t, " tci=0x%x Get request class %u inst 0x%x mask 0x%x", &tci, &cls, &inst, &mask) == 4 &&
			    cls == ONU3G_CLASS) {
				if (nq == sizeof q / sizeof q[0]) {
					overflow++;
					continue;
				}
				q[nq].tci = (u16)tci;
				q[nq].inst = (u16)inst;
				q[nq].mask = (u16)mask;
				q[nq].answered = q[nq].rec_ok = false;
				nq++;
				continue;
			}
			if (strstr(line, " up ONU>OLT ") &&
			    sscanf(t, " tci=0x%x Get response class %u inst 0x%x result %u", &tci, &cls, &inst, &res) == 4 &&
			    cls == ONU3G_CLASS) {
				const char *m = strstr(t, ") mask 0x");
				unsigned rmask = 0xffffffffu;
				if (m)
					(void)sscanf(m, ") mask 0x%x", &rmask);
				/* pair with the latest unanswered request of this TCI */
				for (u32 i = nq; i-- > 0;)
					if (q[i].tci == (u16)tci && !q[i].answered) {
						q[i].answered = true;
						q[i].rec_ok = res == 4 && rmask == 0 && inst == q[i].inst;
						break;
					}
			}
		}
		fclose(f);
		envok = omcid_test_cli_env("mibs/data_1g_8q_us1280_ds512.ini");
		expect(envok, "onu3g recorded: the PPTP template's daemon MIB builds");
		for (u32 i = 0; i < nq; i++) {
			answered += q[i].answered;
			rec_ok += q[i].rec_ok;
			ours_ok += envok && same_as_oem(q[i].tci, q[i].inst, q[i].mask);
		}
		if (envok)
			omcid_test_cli_env_end();
		SAY("onu3g recorded | %s | %u | %u | %u | %u\n", base, nq, answered, rec_ok, ours_ok);
		snprintf(nm, sizeof nm, "onu3g recorded: %s holds Get 441 requests (%u), every one answered in the recording", base, nq);
		expect(nq > 0 && overflow == 0 && answered == nq, nm);
		snprintf(nm, sizeof nm, "onu3g recorded: %s — the recording answered all %u with 4 (unknown ME) and mask 0", base, nq);
		expect(rec_ok == nq, nm);
		snprintf(nm, sizeof nm, "onu3g recorded: %s — ours answers all %u with the OEM ONT's frame, byte for byte", base, nq);
		expect(nq > 0 && ours_ok == nq, nm);
	}
}
OMCID_UTEST(t_onu3g_recorded);
