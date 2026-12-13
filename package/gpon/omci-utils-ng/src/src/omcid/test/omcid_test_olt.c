/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_olt.c — W1344 (W1334 step 4): THE ONE NAMED-MODE MECHANISM (src/omcid/omcid_olt.h). Every check is named
 * "olt mode ..." (the mutants' group, test/cli_mutants.py OLT):
 *   the daemon's round trip    an OLT-G Set -> the kept record in the file -> a restart -> the record loaded -> the mode
 *   once per change            a change of the base's mode re-registers once; the same OLT again never; the log line names
 *                              no OLT value (D12, W1332 S3)
 *   a MIB reset                keeps the mode and blanks the row: the release variants follow the row
 *   the first boot             no record = each persona's last (unconditional) mode
 *   no modes                   no persona in force states modes (the household's: no base, no family — its PTIN serial names
 *                              none, W1414 —; and a family stating none) -> no record is read or written and no mode is decided
 *   the status                 persona.mode {name, modes, from, mib_known, kept_olt {vendor, version, by}, changed_s}
 *   the sections               a MIB text's [common] / [mode A B] headers (omcid_mibfile_section) and their load */
#include "omcid_test.h"
#include "../common/omng_status.h"   /* OMNG_PERSONA_DOC_MAX: the persona member's buffer */
#include "omcid_olt.h"
#include "omcid_persona.h"
#include "omcid_profile.h"
#include "omcid_library.h"
#include "omcid_ubusapi.h"
#include "omcid_rbjson.h"
#include "omcid_oltreq.h"
#include "omcid_config.h"
#include "json/json.h"
#include "str/str.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static struct mib M;
static struct omci_ctx C;
static struct cap K;
static u8 g_rsp[OMCI_BASELINE_LEN];
static struct omci_msg g_r;
static u16 g_tci = 1;

/* the daemon's side: the state file, the request queue, the log */
static struct {
	char file[64];
	long len;
	u32 loads, stores, reregs;
	char line[160];
	u64 now;
} F;
static long h_load(void *u, char *buf, u32 cap)
{
	(void)u;
	F.loads++;
	if (F.len <= 0)
		return -ENOENT;
	memcpy(buf, F.file, (size_t)F.len < cap ? (size_t)F.len : cap);
	return F.len;
}
static int h_store(void *u, const char *line, u32 len)
{
	(void)u;
	F.stores++;
	memcpy(F.file, line, len < sizeof F.file ? len : sizeof F.file);
	F.len = len;
	return 0;
}
static void h_rereg(void *u, const char *line)
{
	(void)u;
	F.reregs++;
	strlcpy(F.line, line, sizeof F.line);
}
static u64 h_now(void *u)
{
	(void)u;
	return F.now;
}
static const struct omcid_olt_hooks H = { NULL, h_load, h_store, h_rereg, h_now };

/* a new process: nothing of the OLT in memory (the file stays) */
static void restart(void)
{
	omcid_olt_reset();
	omcid_olt_hooks_set(&H);
}

/* the profile (base d, stack s) and its MIB built (the modes fixed on the record) */
static void fixb(const struct omcid_persona *d, const struct omcid_persona *s)
{
	omcid_test_persona_set(NULL);
	omcid_test_stack_set(s);
	omcid_test_persona_set(d);
	mib_init(&M);
	cap_ctx(&C, &M, &K);
	K.fake = true;
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	(void)mib_me_create(&M, 131, 0, NULL);   /* (the OLT-G a template's line creates: its init's blank row) */
}

/* a MIB build of the fixture's MIB (an OLT MIB reset, or a re-registration's build), its OLT-G made again */
static void rebuild(void)
{
	(void)mib_reset_ex(&C, &M, true);
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	(void)mib_me_create(&M, 131, 0, NULL);
}

/* the OLT's OLT-G Set of attributes 1 and 3 through the dispatcher (the equipment group's update, the kept record) */
static u8 olt_g(const char *vendor, const u8 *version)
{
	u8 c[20];
	set_be16(c, 0xa000);
	memcpy(c + 2, vendor, 4);
	memcpy(c + 6, version, 14);
	return xfer(&C, &M, g_tci++, OMCI_ACT_SET, 131, 0, c, sizeof c, g_rsp, &g_r) == 0 && g_r.content_len ? g_r.content[0] : 0xff;
}

static const char *mode_name(void)
{
	const struct omcid_persona *b = omcid_persona_get();
	int k = omcid_mode_of(b);
	return k >= 0 ? b->modes[k].name : "";
}

/* persona.mode as the document renders it (the member's text, or "" when none) */
static const char *mode_doc(void)
{
	static char buf[OMNG_PERSONA_DOC_MAX];   /* (persona.json's bound: the member holds cells[] since part O5a (4)) */
	struct omcid_rbjson j;
	strbuf sb;
	const struct omcid_rb_ops *rb;
	const char *m;
	sb_init(&sb, buf, sizeof buf);
	rb = omcid_rbjson_init(&j, &sb, true);
	rb->table_open(rb->u, NULL);
	omcid_test_persona_render(rb);
	rb->table_close(rb->u);
	if (sb.overflow || !(m = strstr(buf, "\"mode\":")))
		return "";
	return m;
}

/* persona.mode's value starts with want (said when not) */
static bool doc_is(const char *want)
{
	const char *d = mode_doc();
	bool ok = strlen(d) > 7 && !strncmp(d + 7, want, strlen(want));
	if (!ok)
		SAY("  olt mode doc: %.300s\n", d);
	return ok;
}

static void hexs(const u8 *b, u32 n, char *out)
{
	static const char X[] = "0123456789abcdef";
	for (u32 i = 0; i < n; i++) {
		out[2 * i] = X[b[i] >> 4];
		out[2 * i + 1] = X[b[i] & 15u];
	}
	out[2 * n] = 0;
}

static void t_olt_mode_roundtrip(void)
{
	static const u8 v[14] = { 'M', 'A', '5', '8', '0', '0', 'V', '1', '0', '0' };
	const struct omcid_persona *g = omcid_persona_find("g010g_r");
	char want[40];
	expect(g != NULL, "olt mode: the library has the G-010G-R");
	if (!g)
		return;
	memset(&F, 0, sizeof F);
	F.now = 5000;
	restart();
	fixb(g, NULL);
	expect(F.loads == 1 && !omcid_olt_kept()->known && str_eq(mode_name(), "alu"),
	       "olt mode: the first build reads the record once; none (the first boot) -> the last mode, alu");
	expect(olt_g("HWTC", v) == OMCI_MR_OK && F.stores == 1 && F.len == 43, "olt mode: a Huawei OLT's OLT-G Set -> "
	       "the record stored (one line: 8 + 28 hex digits, the event)");
	hexs((const u8 *)"HWTC", 4, want);
	hexs(v, 14, want + 8);
	expect(!memcmp(F.file, want, 36) && !memcmp(F.file + 36, " olt_g\n", 7),
	       "olt mode: the line is the vendor id and the version as hex, then the event that identified (olt_g)");
	expect(F.reregs == 1 && omcid_olt_stats()->reregs == 1 && str_eq(mode_name(), "alu"),
	       "olt mode: the base's mode for it (cig) is not the mode in force: ONE re-registration queued; the mode stays the "
	       "build's (alu) until the next build");
	expect(str_eq(F.line, "the OLT changed; the module restarts its registration as the stock ONT would") &&
	       !strstr(F.line, "HWTC") && !strstr(F.line, "48575443") && !strstr(F.line, "MA5800"),
	       "olt mode: the log line names no OLT value (D12)");
	expect(olt_g("HWTC", v) == OMCI_MR_OK && F.stores == 1 && F.reregs == 1,
	       "olt mode: the same OLT again -> nothing written, no second re-registration");
	/* the restart: a new process reads the file at its first build */
	restart();
	fixb(g, NULL);
	expect(F.loads == 2 && omcid_olt_kept()->known && !memcmp(omcid_olt_kept()->vendor, "HWTC", 4) &&
	       str_eq(mode_name(), "cig") && omcid_persona_known(289) && !omcid_persona_known(65296),
	       "olt mode: Set -> the file -> a restart -> the record loaded -> mode cig (the Huawei-mode classes, no ALU class)");
	expect(olt_g("HWTC", v) == OMCI_MR_OK && F.stores == 1 && F.reregs == 1,
	       "olt mode: after the restart the same OLT moves nothing (the record prevents a loop)");
	/* back to an ALCL OLT: alu again, one more re-registration */
	expect(olt_g("ALCL", v) == OMCI_MR_OK && F.stores == 2 && F.reregs == 2 && str_eq(mode_name(), "cig"),
	       "olt mode: an ALCL OLT -> stored, one re-registration, the mode the build's until the next");
	rebuild();   /* the re-registration's build */
	expect(str_eq(mode_name(), "alu") && omcid_persona_known(65296) && !omcid_persona_known(289) && F.reregs == 2,
	       "olt mode: the next build -> alu; nothing queued again");
	/*@ W1444 S4: a read BEFORE the hooks are in place (the configuration's shape step) latches nothing — the first build with
	 * the hooks loads the record as before (W1443 HE2: else the build ran the model's last mode whatever OLT was kept) */
	omcid_olt_reset();
	omcid_olt_hooks_set(NULL);
	{
		u32 l0 = F.loads;
		bool early = !omcid_olt_kept()->known;
		omcid_olt_hooks_set(&H);
		fixb(g, NULL);
		expect(early && F.loads == l0 + 1u && omcid_olt_kept()->known && str_eq(mode_name(), "alu"),
		       "olt mode: a read of the kept record before the hooks are set latches nothing — the build with them loads it "
		       "(the ALCL OLT kept: alu)");
	}
	omcid_olt_reset();
	omcid_olt_hooks_set(NULL);
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_olt_mode_roundtrip);

static void t_olt_mode_reset_keeps(void)
{
	static const u8 v0406[14] = { 4, 6 };
	const struct omcid_persona *g = omcid_persona_find("g010g_r");
	const struct omcid_lib_class *lc;
	if (!g)
		return;
	memset(&F, 0, sizeof F);
	restart();
	fixb(g, NULL);
	expect(olt_g("ALCL", v0406) == OMCI_MR_OK && F.stores == 1 && F.reregs == 0,
	       "olt mode: an ALCL OLT of release 04 06 under the alu mode in force -> kept, nothing to re-register");
	lc = omcid_persona_layout(65281);
	expect(lc && lc->cls.attrs && lc->cls.data_size == 35, "olt mode: the release 04 06 read from the row -> 65281's 32-bit table");
	rebuild();   /* an OLT MIB reset: the row is the OLT-G init's again */
	lc = omcid_persona_layout(65281);
	expect(str_eq(mode_name(), "alu") && omcid_olt_kept()->known && lc && lc->cls.data_size == 39,
	       "olt mode: a MIB reset keeps the mode (alu) and blanks the row — the release variant follows the row (40-bit)");
	expect(olt_g("ALCL", v0406) == OMCI_MR_OK && F.stores == 1 && (lc = omcid_persona_layout(65281)) && lc->cls.data_size == 35,
	       "olt mode: the OLT's next OLT-G Set (the same OLT: nothing written) -> its release again");
	omcid_olt_reset();
	omcid_olt_hooks_set(NULL);
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_olt_mode_reset_keeps);

static void t_olt_mode_first_boot(void)
{
	const struct omcid_persona *g = omcid_library_attach(omcid_persona_find("g010g_r"), NULL, 0);
	const struct omcid_persona *d = omcid_library_attach(omcid_persona_find("g010g_d"), NULL, 0);
	const struct omcid_persona *h = omcid_persona_family_named("huawei");
	memset(&F, 0, sizeof F);
	restart();
	fixb(NULL, NULL);
	expect(g && d && h && g->nmodes == 2 && d->nmodes == 6 && h->nmodes == 2 &&
	       str_eq(g->modes[omcid_mode_of(g)].name, "alu") && str_eq(d->modes[omcid_mode_of(d)].name, "other") &&
	       str_eq(h->modes[omcid_mode_of(h)].name, "huawei"),
	       "olt mode: no record (the first boot) -> each persona's last mode (G-010G-R alu, G-010G-D other, huawei huawei)");
	expect(omcid_mode_of(omcid_persona_family_named("broadcom")) == -1 && omcid_mode_of(NULL) == -1,
	       "olt mode: a persona stating no modes has none");
	omcid_olt_reset();
	omcid_olt_hooks_set(NULL);
}
OMCID_UTEST(t_olt_mode_first_boot);

static void t_olt_mode_none(void)
{
	static const u8 v[14] = { 1, 2, 3 };
	/*@ the household's: serial PTIN, no device, NO family (W1414: PTIN names none); and a family that states no modes (broadcom,
	 * in force under a model of it that states none) */
	const struct omcid_persona *fam[2] = { omcid_persona_family_of("PTIN"), omcid_persona_family_named("broadcom") };
	static const char *const what[2] = { "the household's (no device, no family)", "a family stating no modes (broadcom)" };
	const struct omcid_olt_stats *st;
	char m[200];
	expect(fam[0] == NULL && fam[1] && fam[1]->nmodes == 0, "olt mode: PTIN names no family; the broadcom family states no modes");
	for (u32 i = 0; i < 2; i++) {
		memset(&F, 0, sizeof F);
		restart();
		fixb(NULL, fam[i]);
		snprintf(m, sizeof m, "olt mode: %s — the OLT-G Sets answered", what[i]);
		expect(olt_g("ALCL", v) == OMCI_MR_OK && olt_g("HWTC", v) == OMCI_MR_OK, m);
		st = omcid_olt_stats();
		snprintf(m, sizeof m, "olt mode: %s — no persona in force states modes -> no record read or written, no mode decided, "
			 "nothing re-registers", what[i]);
		expect(F.loads == 0 && F.stores == 0 && F.reregs == 0 && st->loads == 0 && st->stores == 0 && st->decisions == 0 &&
		       st->reregs == 0 && !omcid_olt_kept()->known, m);
		snprintf(m, sizeof m, "olt mode: %s — persona.mode null with no modes", what[i]);
		expect(strncmp(mode_doc(), "\"mode\":null", 11) == 0, m);
		omcid_olt_reset();
		omcid_olt_hooks_set(NULL);
		omcid_test_stack_set(NULL);
	}
}
OMCID_UTEST(t_olt_mode_none);

static void t_olt_mode_status(void)
{
	static const u8 v[14] = { 9, 8, 7 };
	const struct omcid_persona *g = omcid_persona_find("g010g_r");
	char want[160], hv[29];
	if (!g)
		return;
	memset(&F, 0, sizeof F);
	F.now = 7000;
	restart();
	fixb(g, NULL);
	expect(doc_is("{\"name\":\"alu\",\"modes\":[\"cig\",\"alu\"],\"from\":\"model\",\"mib_known\":true,\"kept_olt\":null,"
		      "\"changed_s\":null}"),
	       "olt mode: persona.mode on the first boot — alu, both modes, the device's, its MIB known, no OLT kept");
	(void)olt_g("ZTEG", v);
	rebuild();
	hexs(v, 14, hv);
	snprintf(want, sizeof want, "{\"name\":\"cig\",\"modes\":[\"cig\",\"alu\"],\"from\":\"model\",\"mib_known\":false,"
		 "\"kept_olt\":{\"vendor\":\"5a544547\",\"version\":\"%s\",\"by\":\"olt_g\"},\"changed_s\":7}", hv);
	expect(doc_is(want), "olt mode: persona.mode after a ZTE OLT — cig, the cig mode's MIB not known (the alu text loads), the "
	       "kept OLT, changed_s");
	omcid_test_persona_set(NULL);
	omcid_test_stack_set(omcid_persona_family_named("huawei"));
	expect(doc_is("{\"name\":\"third_party\",\"modes\":[\"third_party\",\"huawei\"],\"from\":\"family\""),
	       "olt mode: no base with modes -> the stack's (huawei: a third party's OLT kept)");
	omcid_olt_reset();
	omcid_olt_hooks_set(NULL);
	omcid_test_stack_set(NULL);
}
OMCID_UTEST(t_olt_mode_status);

static void t_olt_mode_sections(void)
{
	static const struct omcid_mode two[2] = { { .name = "alu", .vendor_op = 1, .vendor = { 'A', 'L', 'C', 'L' } },
						  { .name = "huawei" } };
	struct omcid_persona p;
	memset(&p, 0, sizeof p);
	p.modes = two;
	p.nmodes = 2;
	expect(omcid_mibfile_section("[common]", 8, &p, 0) == 1 && omcid_mibfile_section("[common]\n", 9, NULL, -1) == 1 &&
	       omcid_mibfile_section("[mode alu]", 10, &p, 0) == 1 && omcid_mibfile_section("[mode alu]", 10, &p, 1) == 0 &&
	       omcid_mibfile_section("[mode huawei alu]\r\n", 19, &p, 1) == 1,
	       "olt mode sections: [common] in every mode; [mode A B] in those of the persona's modes");
	expect(omcid_mibfile_section("[mode ztec]", 11, &p, 0) == -1 && omcid_mibfile_section("[mode]", 6, &p, 0) == -1 &&
	       omcid_mibfile_section("[olt_vendor ALCL]", 17, &p, 0) == -1 && omcid_mibfile_section("[mode alu", 9, &p, 0) == -1 &&
	       omcid_mibfile_section("[mode alu] 5", 12, &p, 0) == -1 && omcid_mibfile_section("[mode alu]", 10, NULL, -1) == -1,
	       "olt mode sections: a name the persona lacks, none, another word, no ']', text after it, no modes -> not a header "
	       "(the load fails: a typo never loads two sections)");
}
OMCID_UTEST(t_olt_mode_sections);

/* the self-description classes under the named modes. ME 289 is omcid's Attribute class, and in the G-010G-R's CIG
 * mode (a non-ALCL OLT: MIB_GetTableIndexByClassId takes the Huawei-type tables) libmib's HwVoipImageOld — the model's own class
 * (`replaces`). omcid's transient instance (an attribute id: (attribute - 1) << 12 | class) is its own class's rule: under the
 * model's class that id names an instance the stock ONT does not hold — the model's absent-instance answer, never an instance
 * laid on the model's class */ /*@ TASKS #781 */
static u8 sd_get(u16 cls, u16 inst)
{
	u8 c[2] = { 0x80, 0x00 };
	return xfer(&C, &M, g_tci++, OMCI_ACT_GET, cls, inst, c, sizeof c, g_rsp, &g_r) == 0 && g_r.content_len ? g_r.content[0] :
	       0xff;
}
static bool sd_zero_after(u32 from)
{
	for (u32 i = from; i < g_r.content_len; i++)
		if (g_r.content[i])
			return false;
	return g_r.content_len > from;
}

static void t_olt_mode_selfdesc(void)
{
	static const u8 v[14] = { 9, 8, 7 };
	const struct omcid_persona *g = omcid_persona_find("g010g_r");
	expect(g != NULL, "olt mode selfdesc: the library has the G-010G-R");
	if (!g)
		return;
	memset(&F, 0, sizeof F);
	restart();
	fixb(NULL, NULL);
	/* (omcid's Attribute ME answers every non-table Get 9, the requested attributes in the execution mask: stock2's, the rule
	 * omcid_me_selfdesc.c att_get copies — the instance is served, where an absent one is 5) */
	expect(sd_get(289, 0x0002) == OMCI_MR_ATTR_FAILED && g_r.content_len == 32 && get_be16(g_r.content + 30) == 0x8000,
	       "olt mode selfdesc: no model -> a Get of ME 289 at an attribute id (ONU data's attribute 1) is served by omcid's "
	       "Attribute ME (its 9, execution mask 0x8000)");
	fixb(g, NULL);
	expect(str_eq(mode_name(), "alu") && sd_get(289, 0x0002) == OMCI_MR_UNKNOWN_ME && sd_zero_after(1),
	       "olt mode selfdesc: the G-010G-R in ALU mode -> 289 outside its class set: 4, every other byte 0");
	(void)olt_g("HWTC", v);
	restart();
	fixb(g, NULL);
	expect(str_eq(mode_name(), "cig") && omcid_persona_known(289) && sd_get(289, 0x0002) == OMCI_MR_UNKNOWN_ME_INST &&
	       sd_zero_after(1),
	       "olt mode selfdesc: the G-010G-R in CIG mode (289 = its own HwVoipImageOld) -> an attribute id is an instance it does "
	       "not hold: 5, every other byte 0 (no self-description instance on the model's class)");
	expect(sd_get(289, 0) == OMCI_MR_UNKNOWN_ME_INST && sd_get(287, 0) == OMCI_MR_UNKNOWN_ME && sd_zero_after(1),
	       "olt mode selfdesc: CIG mode -> 289 instance 0 held by no row: 5; 287 (no libmib table): 4");
	omcid_olt_reset();
	omcid_olt_hooks_set(NULL);
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_olt_mode_selfdesc);

/* the MIB upload snapshot names (cls, inst) */
static bool uploads(struct mib *m, u16 cls, u16 inst)
{
	for (u32 i = 0; i < m->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(m, i);
		if (e && e->class_id == cls && e->instance == inst)
			return true;
	}
	return false;
}

/*@ the Sercomm FGS202's daemon MIB (W1325's device, the model sercomm_SCOMFGS202306): its firmware's TWO templates as the sections
 * of its two modes, chosen by the OLT the module KEPT as the FGS202's omcid chooses by mib_file — huawei before any OLT and for
 * any maker's but Nokia's, alu for an ALCL OLT. vendor NULL = no record */
static bool fgs202_build(const struct omcid_persona *g, const char *vendor)
{
	memset(&F, 0, sizeof F);
	if (vendor) {
		hexs((const u8 *)vendor, 4, F.file);
		memset(F.file + 8, '2', 28);
		for (u32 i = 9; i < 36; i += 2)
			F.file[i] = '0';   /* (a version of fourteen spaces) */
		memcpy(F.file + 36, " olt_g\n", 7);
		F.len = 43;
	}
	restart();
	if (!omcid_test_cli_env_text(g->mib, g->mib_len, 160u))
		return false;
	(void)mib_copy_ex(NULL, omcid_test_cli_mib());
	return true;
}

static void t_olt_mode_fgs202_mib(void)
{
	const struct omcid_persona *g = omcid_persona_find("sercomm_fgs202");
	const struct omcid_mibfile_res *res;
	struct mib *dm;
	u32 lines = 0, hw;
	omcid_test_persona_set(g);
	if (!g || !g->mib || !fgs202_build(g, NULL)) {
		omcid_test_persona_set(NULL);
		expect(0, "olt mode fgs202: its daemon MIB builds from its text");
		return;
	}
	for (u32 i = 0; i < g->mib_len; i++)
		lines += g->mib[i] == '\n';
	dm = omcid_test_cli_mib();
	res = omcid_test_cli_tmpl_res();
	hw = res->created;
	expect(res->err == 0 && res->sections == 2 && res->unsupported == 0 && hw == 121 && res->mode_skipped == lines - 2 - hw,
	       "olt mode fgs202: no OLT kept -> mode huawei: the huawei_data_1g_8q section loads whole (121 MEs), alu's left out");
	if (res->err || res->unsupported)
		SAY("  olt mode fgs202: %u created, %u unsupported, %u left out, line %u: %s\n", res->created, res->unsupported,
		    res->mode_skipped, res->err_line, res->msg);
	{
		const struct me *p350 = mib_me_find(dm, 350, 0), *p414 = mib_me_find(dm, 65414, 0), *u = mib_me_find(dm, 257, 0);
		expect(p350 && get_be32(p350->data + 6) == 600 && p350->data[23] == 0 && get_be16(p350->data + 19) == 0xffe8 &&
		       !memcmp(p350->data + 30, "\x05\x39\x77\x05\x39\x77", 6) && p414 && get_be16(p414->data + 21) == 0x400e &&
		       get_be32(p414->data + 25) == 0x03e8c350,
		       "olt mode fgs202: ME 350 / 65414 hold the bytes the FGS202's loader stores (a STR attribute written 0x…; 350's "
		       "attribute 12 '\\x2b' read as a number: 0)");
		expect(u && u->data[27] == 64 && mib_me_find(dm, 278, 0xff00) && !mib_me_find(dm, 278, 0x0143) &&
		       mib_me_find(dm, 65427, 65408) && mib_me_find(dm, 377, 0) && mib_me_find(dm, 160, 0) &&
		       !uploads(dm, 160, 0) && uploads(dm, 350, 0) && uploads(dm, 65427, 377),
		       "olt mode fgs202: the Huawei MIB — 64 schedulers, a scheduler per T-CONT, the Huawei-private MEs uploaded; ME 160 "
		       "in the MIB, never uploaded (the FGS202's class flag)");
	}
	omcid_test_cli_env_end();
	if (!fgs202_build(g, "ALCL")) {
		expect(0, "olt mode fgs202: the ALU MIB builds");
	} else {
		dm = omcid_test_cli_mib();
		res = omcid_test_cli_tmpl_res();
		expect(res->err == 0 && res->sections == 2 && res->mode_skipped == hw && res->unsupported == 10 &&
		       res->created == lines - 2 - hw - 10,
		       "olt mode fgs202: an ALCL OLT kept -> mode alu: the alu_data_1g_8q section (its 10 classes the FGS202 lacks "
		       "passed over), the Huawei section left out");
		expect(!mib_me_find(dm, 350, 0) && !mib_me_find(dm, 65408, 0) && mib_me_find(dm, 278, 0x0143) &&
		       mib_me_find(dm, 278, 0x8000) && !mib_me_find(dm, 65296, 0) && mib_me_find(dm, 257, 0) &&
		       mib_me_find(dm, 257, 0)->data[27] == 9 && !uploads(dm, 160, 0),
		       "olt mode fgs202: the ALU MIB — 9 schedulers, no Huawei-private ME, no 65296 (not the FGS202's class)");
		omcid_test_cli_env_end();
	}
	expect(fgs202_build(g, "ZTEG") && omcid_test_cli_tmpl_res()->created == hw && mib_me_find(omcid_test_cli_mib(), 350, 0),
	       "olt mode fgs202: a ZTE OLT kept -> mode huawei again (the FGS202's rule: anything but ALCL)");
	omcid_test_cli_env_end();
	omcid_olt_reset();
	omcid_olt_hooks_set(NULL);
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_olt_mode_fgs202_mib);

/*@ =========================================================================== W1334 §5.4.1 (part I1): THE IDENTIFICATION
 * the OLT's requests as a Huawei OLT's session sent them — the first frame of each in firmware_stash/omci_public/
 * huawei_ont_dumps/hw_issue119.rec (a Huawei HGU on a Huawei OLT, public; pcap2rec): the MIB reset, the ONU-G Set of battery
 * backup 1, the OLT-G Set (its OLT version — personal, D12 — replaced by fourteen 'V'), a T-CONT Set and a GEM IWTP Create,
 * through the daemon's core (omcid_core_handle) under fresh TCIs. No recording holds a Set of ME 350 (part I1: the 30 raw
 * recordings of firmware_stash/omci_public and every tester log scanned): its frame is written from the family's class layout
 * (attribute 8, four bytes) */
static const char FR_RESET[] = "9e254f0a0002000000000000000000000000000000000000000000000000000000000000000000000000002800000000";
static const char FR_BATT[]  = "9e2f480b0100000000030400010000000000000000000000000000000000000000000000000000000000000000000000";
static const char FR_OLTG[]  = "9e30480b008300000014a000485754435656565656565656565656565656000000000000000000000000000000000000";
static const char FR_TCONT[] = "9ead480b0106800100048000011f00000000000000000000000000000000000000000000000000000000000000000000";
static const char FR_IWTP[]  = "9eb6440b010a000100090002050001000000050000000000000000000000000000000000000000000000000000000000";
static const char FR_350[]   = "9f00480b015e0000000601000000000100000000000000000000000000000000000000000000000000000000000000";
/* the record a rule identifying a vendor none named writes: four and fourteen spaces */
static const char BLANK_HEX[] = "20202020" "2020202020202020202020202020";

static u8 g_ct[OMCI_FRAME_MAX];
static u32 g_ctn;
static int ct_tx(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	(void)ctx;
	g_ctn = len < sizeof g_ct ? len : (u32)sizeof g_ct;
	memcpy(g_ct, frame, g_ctn);
	return 0;
}

/* one frame of the OLT's (hex, as recorded) through the daemon's core under a fresh TCI (the core answers a repeated one from its
 * retransmission cache, never executed): its answer's result, 0xff = none */
static u8 olt_frame(const char *hex)
{
	u8 f[64];
	u32 n = (u32)strlen(hex) / 2u;
	struct omci_msg r;
	for (u32 i = 0; i < n && i < sizeof f; i++) {
		unsigned v = 0;
		(void)sscanf(hex + 2u * i, "%2x", &v);
		f[i] = (u8)v;
	}
	set_be16(f, g_tci++);
	g_ctn = 0;
	(void)omcid_core_handle(&C, &M, f, n, ct_tx, NULL);
	return g_ctn && omci_parse(g_ct, g_ctn, &r) == 0 && r.content_len ? r.content[0] : 0xff;
}

/* the MEs the identification's frames meet (ONU data, ONU-G, ONU2-G, OLT-G), made again after a MIB reset (the test MIB has no
 * template) */
static void ident_mes(void)
{
	static const u16 cls[] = { 2, 256, 257, 131 };
	(void)omcid_mib_origin(&M, OMCID_ORIGIN_OLT);
	for (u32 i = 0; i < ARRAY_LEN(cls); i++)
		if (!mib_me_find(&M, cls[i], 0))
			(void)mib_me_create(&M, cls[i], 0, NULL);
}

static void fixi(const struct omcid_persona *d, const struct omcid_persona *s)
{
	fixb(d, s);
	ident_mes();
}

static const char *fam_mode(const struct omcid_persona *f)
{
	int k = omcid_mode_of(f);
	return k >= 0 ? f->modes[k].name : "";
}

/* the record's line: its hex (36) and its event */
static bool line_is(const char *hex36, const char *event)
{
	size_t n = strlen(event);
	return F.len == (long)(37u + n) && !memcmp(F.file, hex36, 36) && F.file[36] == ' ' && !memcmp(F.file + 37, event, n);
}

static void t_olt_ident_family(void)
{
	const struct omcid_persona *h = omcid_persona_family_named("huawei");
	const struct omcid_olt_stats *st = omcid_olt_stats();
	u16 cls = 0;
	if (!h) {
		expect(0, "olt mode identify: the library has the huawei family");
		return;
	}
	expect(h->nidentify == 2 && h->identify[0].action == OMCI_ACT_SET && h->identify[0].cls == 350 && h->identify[0].open_only &&
	       !memcmp(h->identify[0].vendor, "HWTC", 4) && h->identify[1].action == OMCI_ACT_SET && h->identify[1].cls == 262 &&
	       h->identify[1].open_only && !memcmp(h->identify[1].vendor, "\0\0\0\0", 4),
	       "olt mode identify: the huawei family's list as the library holds it — Set 350 -> HWTC, Set 262 -> none named, "
	       "each while unidentified");
	memset(&F, 0, sizeof F);
	F.now = 3000;
	restart();
	fixi(NULL, h);   /* an HWTC line with no device: the family alone */
	expect(str_eq(fam_mode(h), "huawei") && olt_frame(FR_TCONT) != 0xff && st->rule_fires == 0 && F.stores == 0,
	       "olt mode identify: before the OLT's first MIB reset a T-CONT Set identifies nothing (an identification starts at "
	       "a MIB reset)");
	expect(olt_frame(FR_RESET) == OMCI_MR_OK && st->opened == 1, "olt mode identify: the OLT's MIB reset opens the identification");
	ident_mes();
	expect(olt_frame(FR_BATT) == OMCI_MR_ATTR_FAILED,
	       "olt mode identify: unidentified, nothing kept — the family's last mode (huawei): battery backup 1 -> 9, as "
	       "hw_issue119's HGU answered");
	expect(olt_frame(FR_IWTP) != 0xff && st->rule_fires == 0,
	       "olt mode identify: a GEM IWTP Create — no rule of the family names it (the Create-266 rule is R020's alone)");
	(void)olt_frame(FR_TCONT);
	expect(st->rule_fires == 1 && F.stores == 1 && line_is(BLANK_HEX, "set 262\n"),
	       "olt mode identify: the T-CONT Set identifies an OLT that names no vendor — the record (four and fourteen spaces, "
	       "set 262) stored");
	expect(str_eq(fam_mode(h), "third_party") && st->reregs == 0 && F.reregs == 0 && olt_frame(FR_BATT) == OMCI_MR_OK,
	       "olt mode identify: the family's mode follows it at once (third_party, no re-registration): battery backup 1 -> 0");
	omcid_test_stack_set(h);   /* (the family in force again: test_profile_set re-reads nothing of the OLT) */
	expect(doc_is("{\"name\":\"third_party\",\"modes\":[\"third_party\",\"huawei\"],\"from\":\"family\",\"mib_known\":true,"
		      "\"kept_olt\":{\"vendor\":\"20202020\",\"version\":\"2020202020202020202020202020\",\"by\":\"set 262\"},"
		      "\"changed_s\":3}"),
	       "olt mode identify: persona.mode — the family's list and the record it follows now");
	(void)olt_frame(FR_TCONT);
	expect(st->rule_fires == 1 && F.stores == 1,
	       "olt mode identify: a second T-CONT Set reads no rule — an identification was made since the MIB reset");
	expect(olt_frame(FR_OLTG) == OMCI_MR_OK && st->olt_g_after == 1 && F.stores == 2 && !memcmp(F.file, "48575443", 8) &&
	       line_is(F.file, "olt_g\n") && str_eq(fam_mode(h), "huawei") && olt_frame(FR_BATT) == OMCI_MR_ATTR_FAILED,
	       "olt mode identify: an OLT-G Set naming HWTC after it — the module's own rule reads OLT-G at any time (counted: the "
	       "stock ONT reads it only while its identification is open) — the record HWTC by olt_g, mode huawei: 9");
	/* the next MIB reset: open again; the record is not blanked */
	(void)olt_frame(FR_RESET);
	ident_mes();
	expect(st->opened == 2 && str_eq(fam_mode(h), "huawei") && olt_frame(FR_350) != 0xff && st->rule_fires == 2 && F.stores == 2,
	       "olt mode identify: a MIB reset keeps the record (huawei); a Set of ME 350 identifies a Huawei OLT — the vendor the "
	       "record holds: nothing written");
	(void)olt_frame(FR_TCONT);
	expect(st->rule_fires == 2 && F.stores == 2 && str_eq(fam_mode(h), "huawei"),
	       "olt mode identify: the T-CONT Set after the Set of ME 350 reads no rule (identified)");
	(void)olt_frame(FR_RESET);
	ident_mes();
	(void)olt_frame(FR_TCONT);
	expect(st->rule_fires == 3 && F.stores == 3 && line_is(BLANK_HEX, "set 262\n") && str_eq(fam_mode(h), "third_party"),
	       "olt mode identify: the next MIB reset — the T-CONT Set identifies a third party's OLT again: written, third_party");
	(void)olt_frame(FR_RESET);
	ident_mes();
	(void)olt_frame(FR_TCONT);
	(void)olt_frame(FR_350);
	expect(st->rule_fires == 4 && F.stores == 3 && str_eq(fam_mode(h), "third_party"),
	       "olt mode identify: the same identification once more: nothing written; the Set of ME 350 after it reads no rule");
	(void)olt_frame(FR_RESET);
	ident_mes();
	(void)olt_frame(FR_350);
	expect(st->rule_fires == 5 && F.stores == 4 && !memcmp(F.file, "48575443", 8) && line_is(F.file, "set 350\n") &&
	       str_eq(fam_mode(h), "huawei") && st->reregs == 0,
	       "olt mode identify: a Set of ME 350 while open: a Huawei OLT none version named, written with its event (set 350)");
	/* hw_issue119's own order: the MIB reset, then OLT-G naming HWTC — the identification made by the module's rule; the T-CONT
	 * Set after it reads no rule */
	(void)olt_frame(FR_RESET);
	ident_mes();
	(void)olt_frame(FR_OLTG);
	(void)olt_frame(FR_TCONT);
	expect(st->rule_fires == 5 && st->olt_g_after == 1 && F.stores == 5 && line_is(F.file, "olt_g\n") &&
	       str_eq(fam_mode(h), "huawei"),
	       "olt mode identify: MIB reset, OLT-G naming HWTC (identified by it: the version now named, written), then a T-CONT "
	       "Set — no rule reads: huawei");
	/* a new process: the record read back with its event; no MIB reset seen yet -> no rule reads */
	restart();
	fixi(NULL, h);
	expect(omcid_olt_kept()->known && omcid_olt_kept_by(&cls) == 0 && !memcmp(omcid_olt_kept()->vendor, "HWTC", 4) &&
	       !memcmp(omcid_olt_kept()->version, "VVVVVVVVVVVVVV", 14) && str_eq(fam_mode(h), "huawei"),
	       "olt mode identify: a restart reads the record with its event (olt_g) and version: huawei");
	(void)olt_frame(FR_TCONT);
	expect(st->rule_fires == 0 && F.stores == 5, "olt mode identify: after the restart, a T-CONT Set before the OLT's MIB reset "
	       "reads no rule");
	omcid_olt_reset();
	omcid_olt_hooks_set(NULL);
	omcid_test_stack_set(NULL);
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_olt_ident_family);

/* THE WALK: a model that states modes gives the list — its own rule identifies, the family's rules are not read (ONE list,
 * never a merge); a MIB-shaping model's list re-registers once (the FGS202's modes: its text's sections), the family's list
 * reads the same record at once */
static void t_olt_ident_walk(void)
{
	static const struct omcid_ident_rule one[1] = { { .cls = 266, .action = OMCI_ACT_CREATE, .open_only = true,
							  .vendor = { 'A', 'L', 'C', 'L' } } };
	static struct omcid_persona md;
	const struct omcid_persona *fgs = omcid_persona_find("sercomm_fgs202");
	const struct omcid_persona *h = omcid_persona_family_named("huawei");
	const struct omcid_olt_stats *st = omcid_olt_stats();
	if (!fgs || !h || fgs->nmodes != 2) {
		expect(0, "olt mode identify walk: the library has the FGS202 (two modes) and the huawei family");
		return;
	}
	md = *fgs;
	md.family_name = NULL;   /* (no family of its own: the serial's — the huawei family — is the layer under it) */
	md.identify = one;
	md.nidentify = 1;
	memset(&F, 0, sizeof F);
	restart();
	fixi(&md, h);
	expect(omcid_olt_walk(omcid_profile_get()) == omcid_persona_get() && omcid_profile_get()->family == h &&
	       str_eq(mode_name(), "huawei") && str_eq(fam_mode(h), "huawei"),
	       "olt mode identify walk: a model stating modes over the huawei family — the walk gives the model's list (no record: "
	       "huawei, the last of each)");
	(void)olt_frame(FR_RESET);
	ident_mes();
	(void)olt_frame(FR_TCONT);
	expect(st->rule_fires == 0 && F.stores == 0 && str_eq(fam_mode(h), "huawei"),
	       "olt mode identify walk: a T-CONT Set — the family's rule is not read under a model that states modes");
	(void)olt_frame(FR_IWTP);
	expect(st->rule_fires == 1 && F.stores == 1 && !memcmp(F.file, "414c434c", 8) && line_is(F.file, "create 266\n") &&
	       F.reregs == 1 && str_eq(mode_name(), "huawei") && str_eq(fam_mode(h), "third_party"),
	       "olt mode identify walk: the model's Create-266 rule identifies (ALCL): stored; the model's list shapes its MIB — ONE "
	       "re-registration, its mode the build's until then; the family's list follows the same record at once");
	rebuild();
	expect(str_eq(mode_name(), "alu") && F.reregs == 1, "olt mode identify walk: the re-registration's build -> alu; nothing "
	       "queued again");
	omcid_olt_reset();
	omcid_olt_hooks_set(NULL);
	omcid_test_stack_set(NULL);
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_olt_ident_walk);

/*@ THE HOUSEHOLD'S PATH: no persona in force states modes (no device, no family: its PTIN serial names none, W1414) — and a
 * family that states none (broadcom): the identification looks at no request: a MIB reset opens nothing, no rule is read,
 * nothing is kept */
static void t_olt_ident_none(void)
{
	const struct omcid_olt_stats *st = omcid_olt_stats();
	const struct omcid_persona *fam[2] = { omcid_persona_family_of("PTIN"), omcid_persona_family_named("broadcom") };
	static const char *const what[2] = { "the household's path (no device, no family)", "a family stating no modes (broadcom)" };
	char m[200];
	for (u32 i = 0; i < 2; i++) {
		memset(&F, 0, sizeof F);
		restart();
		fixi(NULL, fam[i]);
		(void)olt_frame(FR_RESET);
		ident_mes();
		(void)olt_frame(FR_TCONT);
		(void)olt_frame(FR_IWTP);
		(void)olt_frame(FR_350);
		(void)olt_frame(FR_OLTG);
		snprintf(m, sizeof m, "olt mode identify: %s — no request looked at, nothing kept", what[i]);
		expect((i || fam[0] == NULL) && st->opened == 0 && st->rule_fires == 0 && st->olt_g_after == 0 && st->loads == 0 &&
		       st->stores == 0 && F.loads == 0 && F.stores == 0 && F.reregs == 0 && !omcid_olt_kept()->known, m);
		omcid_olt_reset();
		omcid_olt_hooks_set(NULL);
		omcid_test_stack_set(NULL);
	}
}
OMCID_UTEST(t_olt_ident_none);

/* THE RECORD'S LINE: each event reads back; a line of another form is no record (the step-4 line had no event) */
static void t_olt_ident_record(void)
{
	static const struct { const char *ev; u8 act; u16 cls; } OK[] = {
		{ " olt_g\n", 0, 0 }, { " set 350\n", OMCI_ACT_SET, 350 }, { " create 266\n", OMCI_ACT_CREATE, 266 },
		{ " set 65535", OMCI_ACT_SET, 65535 },
	};
	static const char *const BAD[] = { "\n", " olt_x\n", " set 0\n", " set 0350\n", " set 65536\n", " create\n", " get 350\n",
					   " set 35a\n", "  set 350\n" };
	bool good = true, bad = false;
	for (u32 i = 0; i < ARRAY_LEN(OK) + ARRAY_LEN(BAD); i++) {
		const char *ev = i < ARRAY_LEN(OK) ? OK[i].ev : BAD[i - ARRAY_LEN(OK)];
		u16 cls = 0;
		u8 act;
		memset(&F, 0, sizeof F);
		memcpy(F.file, BLANK_HEX, 36);
		strlcpy(F.file + 36, ev, sizeof F.file - 36u);
		F.len = (long)strlen(F.file);
		restart();
		act = omcid_olt_kept_by(&cls);
		if (i < ARRAY_LEN(OK))
			good = good && omcid_olt_kept()->known && act == OK[i].act && cls == OK[i].cls &&
			       !memcmp(omcid_olt_kept()->vendor, "    ", 4);
		else
			bad = bad || omcid_olt_kept()->known;
	}
	expect(good, "olt mode identify record: olt_g, set N, create N read back (a vendor none named: four spaces)");
	expect(!bad, "olt mode identify record: an event of another form (none, a word, 0, a leading zero, past 65535, another "
	       "action, a letter, two spaces) -> no record");
	omcid_olt_reset();
	omcid_olt_hooks_set(NULL);
}
OMCID_UTEST(t_olt_ident_record);

/* THE LOADER: `identify` beside the modes of the document that states them — a family's, a model's own, a table document's
 * (taken at the attach with its modes); each refusal named */
#define ID_DIR "IDLIB/"
#define ID_SHA "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
static const char *g_idlib, *g_idtab;
static long id_read(void *user, const char *path, char *buf, u32 cap)
{
	const char *t = NULL;
	size_t n;
	if (strncmp(path, ID_DIR, sizeof ID_DIR - 1))
		return omcid_test_lib_read(user, path, buf, cap);
	if (str_eq(path + sizeof ID_DIR - 1, "personas.json"))
		t = g_idlib;
	else if (str_eq(path + sizeof ID_DIR - 1, "oem_tables/" ID_SHA ".json"))
		t = g_idtab;
	if (!t)
		return -ENOENT;
	if ((n = strlen(t)) >= cap)
		return -EFBIG;
	memcpy(buf, t, n + 1);
	for (char *s = buf; *s; s++)
		if (*s == '\'')
			*s = '"';
	return omcid_test_fmt4(buf, cap);
}
static const struct omcid_library *id_load(const char *lib, const char *tab)
{
	omcid_test_lib_sweep();
	g_idlib = lib;
	g_idtab = tab;
	return omcid_library_refresh(ID_DIR "personas.json", omcid_test_lib_tmpl(), NULL, id_read, NULL, NULL);
}

#define ID_FAM_HEAD "{'name': 'f1', 'label': 'F', 'maker': 'M', 'software': 's', 'maker_codes': ['AAAA'], 'modes': [{'name': " \
		    "'other', 'when': {'olt_identified': true, 'olt_vendor_not': 'AAAA'}}, {'name': 'own'}]"
#define ID_LIB(fam_ident, devs) \
	"{'format': 4, 'oem_tables': [{'id': 't1', 'sha256': '" ID_SHA "', 'label': 'T'}], 'devices': [" devs "], " \
	"'families': [" ID_FAM_HEAD fam_ident "}]}"
#define ID_D1 "{'name': 'd1', 'label': 'x', 'evidence': 'provisional', 'oem_tables': {'id': 't1', 'sha256': '" ID_SHA "'}}"
#define ID_D2(ident) "{'name': 'd2', 'label': 'y', 'evidence': 'provisional', 'modes': [{'name': 'a', 'when': {'olt_vendor': " \
		     "'ALCL'}}, {'name': 'b'}]" ident "}"
#define ID_TAB(ident) "{'id': 't1', 'sha256': '" ID_SHA "', 'modes': [{'name': 'x', 'when': {'olt_vendor': 'BBBB'}}, {'name': " \
		      "'y'}]" ident ", 'known_classes': {'v': [2, 256]}, 'classes': []}"

static const struct omcid_persona *id_entry(const struct omcid_library *l, const char *name)
{
	for (u32 i = 0; l && i < l->n; i++)
		if (str_eq(l->p[i].name, name))
			return &l->p[i];
	return NULL;
}

static void t_olt_ident_loader(void)
{
	static const char GOOD[] = ID_LIB(", 'identify': [{'on': {'set': 262}, 'while': 'unidentified', 'as': {'vendor': ''}}, "
					  "{'on': {'set': 350}, 'as': {'vendor': 'AAAA'}}]",
					  ID_D1 ", " ID_D2(", 'identify': [{'on': {'create': 266}, 'while': 'unidentified', "
							   "'as': {'vendor': 'ALCL'}}]"));
	static const char TAB[] = ID_TAB(", 'identify': [{'on': {'set': 65000}, 'while': 'unidentified', 'as': {'vendor': "
					 "'BBBB'}}]");
	static const struct { const char *lib, *tab, *want; } BAD[] = {
		{ "{'format': 4, 'devices': [], 'families': [{'name': 'f1', 'label': 'F', 'maker': 'M', 'software': 's', "
		  "'identify': [{'on': {'set': 262}, 'as': {'vendor': ''}}]}]}", NULL, "only beside the entry's own modes" },
		{ ID_LIB(", 'identify': [{'on': {'set': 131}, 'as': {'vendor': 'AAAA'}}]", ID_D1), NULL, "OLT-G" },
		{ ID_LIB(", 'identify': [{'on': {'set': 262}, 'as': {'vendor': ''}}, {'on': {'set': 262}, 'as': {'vendor': 'AAAA'}}]",
			 ID_D1), NULL, "same request" },
		{ ID_LIB(", 'identify': [{'on': {'set': 262}, 'while': 'identified', 'as': {'vendor': ''}}]", ID_D1), NULL, "while is" },
		{ ID_LIB(", 'identify': [{'on': {'set': 262}, 'as': {'vendor': 'AAA'}}]", ID_D1), NULL, "as is" },
		{ ID_LIB(", 'identify': [{'on': {'set': 262, 'create': 266}, 'as': {'vendor': ''}}]", ID_D1), NULL, "each rule" },
		{ ID_LIB(", 'identify': [{'on': {'set': 1}, 'as': {'vendor': ''}}, {'on': {'set': 2}, 'as': {'vendor': ''}}, "
			 "{'on': {'set': 3}, 'as': {'vendor': ''}}, {'on': {'set': 4}, 'as': {'vendor': ''}}, {'on': {'set': 5}, 'as': "
			 "{'vendor': ''}}, {'on': {'set': 6}, 'as': {'vendor': ''}}, {'on': {'set': 7}, 'as': {'vendor': ''}}, {'on': "
			 "{'set': 8}, 'as': {'vendor': ''}}, {'on': {'set': 9}, 'as': {'vendor': ''}}]", ID_D1), NULL, "1-8 rules" },
		{ ID_LIB("", "{'name': 'd1', 'label': 'x', 'evidence': 'provisional', 'oem_tables': {'id': 't1', 'sha256': '" ID_SHA
			 "'}, 'identify': [{'on': {'set': 262}, 'as': {'vendor': ''}}]}"), NULL, "only beside the entry's own modes" },
	};
	const struct omcid_library *l;
	const struct omcid_persona *f, *d1, *d2, *a;
	char why[192] = "";
	bool bad = false;
	l = id_load(GOOD, TAB);
	f = id_entry(l, "f1");
	d1 = id_entry(l, "d1");
	d2 = id_entry(l, "d2");
	a = d1 ? omcid_library_attach(d1, why, sizeof why) : NULL;
	if (!l || !l->loaded)
		SAY("  olt mode identify loader: %s\n", l ? l->error : "no library");
	expect(f && f->nidentify == 2 && f->identify[0].action == OMCI_ACT_SET && f->identify[0].cls == 262 &&
	       f->identify[0].open_only && !memcmp(f->identify[0].vendor, "\0\0\0\0", 4) && f->identify[1].cls == 350 &&
	       !f->identify[1].open_only && !memcmp(f->identify[1].vendor, "AAAA", 4),
	       "olt mode identify loader: a family's list beside its modes (a rule without while: read at any time)");
	expect(d2 && d2->nidentify == 1 && d2->identify[0].action == OMCI_ACT_CREATE && d2->identify[0].cls == 266 &&
	       !memcmp(d2->identify[0].vendor, "ALCL", 4), "olt mode identify loader: a model's own list beside its own modes");
	if (!a)
		SAY("  olt mode identify loader: attach: %s\n", why);
	expect(d1 && !d1->nidentify && a && a->nmodes == 2 && a->nidentify == 1 && a->identify[0].cls == 65000 &&
	       !memcmp(a->identify[0].vendor, "BBBB", 4),
	       "olt mode identify loader: a table document's list travels with its modes (the entry names it; the attach takes it)");
	for (u32 i = 0; i < ARRAY_LEN(BAD); i++) {
		l = id_load(BAD[i].lib, BAD[i].tab ? BAD[i].tab : TAB);
		if (!l || l->loaded || !strstr(l->error, BAD[i].want)) {
			SAY("  olt mode identify loader: case %u: %s\n", (unsigned)i, l ? (l->loaded ? "loaded" : l->error) : "none");
			bad = true;
		}
	}
	l = id_load(ID_LIB("", ID_D1), ID_TAB(""));
	d1 = id_entry(l, "d1");
	a = d1 ? omcid_library_attach(d1, why, sizeof why) : NULL;
	bad = bad || !a || a->nidentify;
	l = id_load(ID_LIB("", ID_D1), "{'id': 't1', 'sha256': '" ID_SHA "', 'identify': [{'on': {'set': 262}, 'as': {'vendor': "
				       "''}}], 'known_classes': {'v': [2]}, 'classes': []}");
	d1 = id_entry(l, "d1");
	why[0] = 0;
	a = d1 ? omcid_library_attach(d1, why, sizeof why) : NULL;
	if (a || !strstr(why, "identify")) {
		SAY("  olt mode identify loader: a table without modes: %s\n", a ? "attached" : why);
		bad = true;
	}
	expect(!bad, "olt mode identify loader: refused, each named — no modes beside it, OLT-G's Set, one request twice, another "
	       "while, a vendor of three, two events, nine rules, a device's own beside its table's; a table's without modes");
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_olt_ident_loader);

/*@ =========================================================================== W1334 §5.4.1 (part I2): THE IDENTIFICATION SHOWN
 * persona.mode.kept_olt.by — the event that made the record the list in force was decided on (olt_g: the OLT's own OLT-G;
 * set N / create N: a request an `identify` rule reads); kept_olt null until an identification is held. And THE ONE LOG LINE
 * of the module's OLT-G rule changing the record after an identification made since the OLT's last MIB reset — it names no
 * vendor and no version (D12: the member carries them) */
static struct {
	u32 n;
	char line[320];
} L;
static void l_log(void *u, int prio, const char *line)
{
	(void)u;
	(void)prio;
	L.n++;
	strlcpy(L.line, line, sizeof L.line);
}
static const struct omcid_oltreq_hooks LH = { .log = l_log };

/* persona.mode.kept_olt as the document renders it starts with want (said when not) */
static bool kept_is(const char *want)
{
	const char *d = mode_doc(), *k = strstr(d, "\"kept_olt\":");
	bool ok = k && !strncmp(k + 11, want, strlen(want));
	if (!ok)
		SAY("  olt mode kept_olt: %.300s\n", k ? k + 11 : d);
	return ok;
}

static bool line_names_no_olt(void)
{
	return !strstr(L.line, "HWTC") && !strstr(L.line, "48575443") && !strstr(L.line, "ALCL") && !strstr(L.line, "VVVV") &&
	       !strstr(L.line, "5656");
}

static void t_olt_ident_shown(void)
{
	static const struct omcid_ident_rule one[1] = { { .cls = 266, .action = OMCI_ACT_CREATE, .open_only = true,
							  .vendor = { 'A', 'L', 'C', 'L' } } };
	static const u8 v[14] = { 9, 8, 7 };
	static struct omcid_persona md;
	const struct omcid_persona *h = omcid_persona_family_named("huawei");
	const struct omcid_persona *fgs = omcid_persona_find("sercomm_fgs202");
	const struct omcid_olt_stats *st = omcid_olt_stats();
	char want[200], hv[29];
	if (!h || !fgs || fgs->nmodes != 2) {
		expect(0, "olt mode shown: the library has the huawei family and the FGS202 (two modes)");
		return;
	}
	/* A FAMILY'S LIST: the record now */
	memset(&F, 0, sizeof F);
	memset(&L, 0, sizeof L);
	F.now = 4000;
	restart();
	omcid_oltreq_hooks_set(&LH);
	fixi(NULL, h);
	omcid_test_stack_set(h);
	expect(kept_is("null,"), "olt mode shown: no record (the first boot) -> kept_olt null: nothing identified yet");
	(void)olt_frame(FR_RESET);
	ident_mes();
	(void)olt_frame(FR_TCONT);
	omcid_test_stack_set(h);
	expect(st->rule_fires == 1 && L.n == 0 &&
	       kept_is("{\"vendor\":\"20202020\",\"version\":\"2020202020202020202020202020\",\"by\":\"set 262\"}"),
	       "olt mode shown: a rule's identification (the T-CONT Set) -> kept_olt by \"set 262\"; nothing logged");
	expect(olt_frame(FR_OLTG) == OMCI_MR_OK && st->olt_g_after == 1 && L.n == 1 &&
	       !strncmp(L.line, "[omcid] the OLT named itself in an OLT-G Set after another of its requests", 74) &&
	       line_names_no_olt(),
	       "olt mode shown: OLT-G naming HWTC after that identification -> ONE log line, naming no vendor and no version");
	omcid_test_stack_set(h);
	expect(kept_is("{\"vendor\":\"48575443\",\"version\":\"5656565656565656565656565656\",\"by\":\"olt_g\"}"),
	       "olt mode shown: kept_olt by \"olt_g\" — the event that last changed the record, never the one before");
	/* the next MIB reset: the same OLT names itself first (no change), then another vendor in the same session (a change after
	 * an identification: logged again); the MIB reset after: another vendor FIRST — the identification it makes is no change
	 * after one: nothing logged */
	(void)olt_frame(FR_RESET);
	ident_mes();
	(void)olt_frame(FR_OLTG);
	expect(L.n == 1 && st->olt_g_after == 1, "olt mode shown: the OLT-G naming the record's OLT first after a MIB reset: nothing "
	       "changes, nothing logged");
	expect(olt_g("ALCL", v) == OMCI_MR_OK && st->olt_g_after == 2 && L.n == 2 && line_names_no_olt(),
	       "olt mode shown: a second OLT-G in that session naming another vendor -> logged again (no vendor in it)");
	(void)olt_frame(FR_RESET);
	ident_mes();
	expect(olt_g("ZTEG", v) == OMCI_MR_OK && F.stores == 4 && st->olt_g_after == 2 && L.n == 2,
	       "olt mode shown: OLT-G naming another vendor FIRST after a MIB reset -> the record changes, nothing logged");
	omcid_test_stack_set(h);
	hexs(v, 14, hv);
	snprintf(want, sizeof want, "{\"vendor\":\"5a544547\",\"version\":\"%s\",\"by\":\"olt_g\"}", hv);
	expect(kept_is(want), "olt mode shown: kept_olt the ZTE OLT, by olt_g");
	/* A MODEL'S LIST: the record its last MIB build read, and that record's event */
	md = *fgs;
	md.family_name = NULL;
	md.identify = one;
	md.nidentify = 1;
	memset(&F, 0, sizeof F);
	memset(&L, 0, sizeof L);
	restart();
	omcid_oltreq_hooks_set(&LH);
	fixi(&md, h);
	(void)olt_g("ZTEG", v);
	expect(F.stores == 1 && F.reregs == 0 && kept_is("null,"),
	       "olt mode shown: a model's list — a ZTE OLT kept (its mode, huawei, the one in force): kept_olt null until a build "
	       "reads the record");
	rebuild();
	expect(kept_is(want), "olt mode shown: the next build -> kept_olt the ZTE OLT, by olt_g");
	(void)olt_frame(FR_RESET);
	ident_mes();
	(void)olt_frame(FR_IWTP);
	expect(F.stores == 2 && F.reregs == 1 && line_is("414c434c" "2020202020202020202020202020", "create 266\n") &&
	       kept_is(want),
	       "olt mode shown: the model's Create-266 rule identifies ALCL (stored, one re-registration) -> the model's kept_olt is "
	       "still the build's record AND its event (olt_g) until the next build");
	omcid_test_persona_set(NULL);
	omcid_test_stack_set(h);
	expect(kept_is("{\"vendor\":\"414c434c\",\"version\":\"2020202020202020202020202020\",\"by\":\"create 266\"}"),
	       "olt mode shown: the family's list over the same record reads it now: by \"create 266\"");
	omcid_test_stack_set(h);   /* (the model in force again, over the same MIB) */
	omcid_test_persona_set(&md);
	rebuild();
	expect(kept_is("{\"vendor\":\"414c434c\",\"version\":\"2020202020202020202020202020\",\"by\":\"create 266\"}") &&
	       str_eq(mode_name(), "alu") && L.n == 0,
	       "olt mode shown: the re-registration's build -> the model's kept_olt is the new record, by \"create 266\"; no OLT-G "
	       "line (no OLT-G Set changed it)");
	omcid_oltreq_hooks_set(NULL);
	omcid_olt_reset();
	omcid_olt_hooks_set(NULL);
	omcid_test_stack_set(NULL);
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_olt_ident_shown);

/*@ =========================================================================== W1334 §5.4.1 (part I2): THE RULES TRAVEL WITH THE
 * MODES — a model's own `identify` is hashed where its modes are (omcid_profile.c k_mode: the keys) and exported beside them
 * (x_modes): a synthetic model with rules of its own, its twin without them and a second twin under another name (the control:
 * the name is in no key); the export, installed as a local profile with nothing else, resolves to the key it was made from */
#define CA_DEV(name, ident) "{\"name\":\"" name "\",\"label\":\"C\",\"evidence\":\"provisional\",\"modes\":[{\"name\":\"a\"," \
	"\"when\":{\"olt_vendor\":\"ALCL\"}},{\"name\":\"b\"}]" ident ",\"classes\":[{\"class\":65001,\"mode\":\"a\",\"attrs\":" \
	"[{\"n\":1,\"size\":2,\"access\":\"R\"}]},{\"class\":65001,\"attrs\":[{\"n\":1,\"size\":2,\"access\":\"R\"}]}]}"
#define CA_RULES ",\"identify\":[{\"on\":{\"create\":266},\"while\":\"unidentified\",\"as\":{\"vendor\":\"ALCL\"}},{\"on\":" \
	"{\"set\":262},\"as\":{\"vendor\":\"\"}}]"
static const char CA_LIB[] = "{\"format\":4,\"devices\":[" CA_DEV("c_rules", CA_RULES) "," CA_DEV("c_twin", "") ","
	CA_DEV("c_twin2", "") "],\"families\":[]}";
#define CA_DIR "CALOCAL/"
static char g_cjson[OMCID_LIB_LOCAL_TEXT_MAX], g_cname[40];
static const char *g_cu;
static long cu_uci(void *u, const char *path, char *out, u32 cap)
{
	(void)u;
	return g_cu && str_eq(path, "gpon.onu.persona") ? (long)strlcpy(out, g_cu, cap) : -1;
}
static int cu_env(void *u, const char *name, char *out, u32 cap)
{
	(void)u;
	(void)name;
	(void)out;
	(void)cap;
	return -16;
}
static void cu_resolve(struct omcid_cfg *c, const char *name)
{
	struct omcid_cfg_io io = { .uci_get = cu_uci, .env_get = cu_env };
	g_cu = name;
	omcid_cfg_resolve(c, 0, &io);
	g_cu = NULL;
}
static long ca_read(void *user, const char *path, char *buf, u32 cap)
{
	size_t n;
	if (strncmp(path, CA_DIR, sizeof CA_DIR - 1))
		return omcid_test_lib_read(user, path, buf, cap);
	if (strncmp(path + sizeof CA_DIR - 1, g_cname, strlen(g_cname)) || !str_eq(path + sizeof CA_DIR - 1 + strlen(g_cname),
										     ".json"))
		return -ENOENT;
	if ((n = strlen(g_cjson)) >= cap)
		return -EFBIG;
	memcpy(buf, g_cjson, n + 1);
	return (long)n;
}
static long ca_list(void *user, const char *dir, char *names, u32 cap)
{
	int n;
	(void)user;
	if (!str_eq(dir, CA_DIR))
		return -ENOENT;
	n = snprintf(names, cap, "%s.json", g_cname);
	return n < 0 || (u32)n + 1u > cap ? -EFBIG : (long)n + 1;
}
/* the export's device and model as a local profile file (what the installer writes; the model has no template) */
static bool ca_local(const char *exp)
{
	struct jv doc, dev, mod, nm;
	strbuf sb;
	if (!jv_strict(exp, (u32)strlen(exp), 16, true, &doc) || !jv_get(doc, "device", &dev) || !jv_get(dev, "name", &nm) ||
	    !jv_str(nm, g_cname, sizeof g_cname) || !jv_get(doc, "model", &mod))
		return false;
	sb_init(&sb, g_cjson, sizeof g_cjson);
	sb_puts(&sb, "{\"format\": 4, \"device\": ");
	sb_putn(&sb, dev.p, dev.n);
	sb_puts(&sb, ", \"model\": ");
	sb_putn(&sb, mod.p, mod.n);
	sb_putc(&sb, '}');
	return sb_ok(&sb);
}

static bool rules_equal(const struct omcid_persona *x, const struct omcid_persona *y)
{
	if (!x || !y || x->nidentify != y->nidentify)
		return false;
	for (u8 i = 0; i < x->nidentify; i++)
		if (x->identify[i].cls != y->identify[i].cls || x->identify[i].action != y->identify[i].action ||
		    x->identify[i].open_only != y->identify[i].open_only || memcmp(x->identify[i].vendor, y->identify[i].vendor, 4))
			return false;
	return true;
}

static void t_olt_ident_carried(void)
{
	static struct omcid_cfg a, b, b2, c;
	static char exp[65536];
	const struct omcid_library *l = omcid_test_lib_load(CA_LIB, NULL, NULL, NULL), *l2;
	strbuf sb;
	char why[200] = "";
	bool ok;
	if (!l || !l->loaded) {
		SAY("  olt mode carried: %s\n", l ? l->error : "no library");
		expect(0, "olt mode carried: the synthetic library loads");
		omcid_test_lib_sweep();
		return;
	}
	cu_resolve(&a, "c_rules");
	cu_resolve(&b, "c_twin");
	cu_resolve(&b2, "c_twin2");
	ok = a.prof.base && b.prof.base && b2.prof.base && a.prof.base->nidentify == 2 && !b.prof.base->nidentify;
	expect(ok && str_eq(b.prof.key, b2.prof.key) && str_eq(b.prof.model_key, b2.prof.model_key) &&
	       str_eq(b.prof.base_key, b2.prof.base_key),
	       "olt mode carried: the control — two twins without rules under two names have the same keys (no name in a key)");
	expect(ok && !str_eq(a.prof.key, b.prof.key) && !str_eq(a.prof.model_key, b.prof.model_key) &&
	       !str_eq(a.prof.base_key, b.prof.base_key),
	       "olt mode carried: a model with `identify` rules of its own -> key, model_key and base.key differ from its twin's "
	       "without them (the rules are hashed with its modes)");
	sb_init(&sb, exp, sizeof exp);
	ok = omcid_profile_export(&a, &sb, why, sizeof why) == 0 && sb_ok(&sb);
	if (!ok)
		SAY("  olt mode carried: the export refused: %s\n", why);
	expect(ok && strstr(exp, "\"identify\":[{\"on\":{\"create\":266},\"while\":\"unidentified\",\"as\":{\"vendor\":\"ALCL\"}},"
				 "{\"on\":{\"set\":262},\"as\":{\"vendor\":\"\"}}]"),
	       "olt mode carried: the export states the model's rules beside its modes, as the loader reads them");
	ok = ok && ca_local(exp);
	l2 = ok ? omcid_test_lib_load(CA_LIB, CA_DIR, ca_read, ca_list) : NULL;
	ok = l2 && l2->loaded && l2->nlocal == 1 && l2->local[0].loaded;
	if (!ok)
		SAY("  olt mode carried: the local profile: %s\n  %.800s\n", l2 && l2->nlocal ? l2->local[0].error : "none", g_cjson);
	if (ok)
		cu_resolve(&c, g_cname);
	ok = ok && c.prof.base && c.prof.base->local && rules_equal(c.prof.base, a.prof.base);
	expect(ok && str_eq(c.prof.key, a.prof.key) && str_eq(c.prof.model_key, a.prof.model_key),
	       "olt mode carried: the export, installed as a local profile alone, imports as itself — its rules, its key and "
	       "model_key the ones it was made from");
	if (!ok || !str_eq(c.prof.key, a.prof.key))
		SAY("  olt mode carried: key %s -> %s, model_key %s -> %s\n  %.1200s\n", a.prof.key, c.prof.key, a.prof.model_key,
		    c.prof.model_key, exp);
	omcid_test_lib_sweep();
}
OMCID_UTEST(t_olt_ident_carried);
