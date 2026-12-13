/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_soe.c — W1447 part USO: omcid's side of the upstream grant scheme's starting point (omcid_soe.h): the status member
 * says which source chose (the one precedence over the record, the kept OLT, the owner's setting and the learning switch), and
 * the keeper writes nothing while nothing changes (the rules themselves: src/common/soe_test.c). Fake files through the hooks. */
#include "omcid_test.h"
#include "omcid_soe.h"
#include "omcid_rbjson.h"
#include <string.h>
#include <stdio.h>

static const char *g_rec, *g_alarm;
static u32 g_wr;
static bool fk_read(void *u, const char *path, char *out, u32 cap)
{
	const char *t = !strcmp(path, OMNG_SOE_REC_PATH) ? g_rec : strstr(path, "gtc_alarm") ? g_alarm : NULL;
	(void)u;
	if (!t)
		return false;
	snprintf(out, cap, "%s", t);
	return true;
}
static bool fk_write(void *u, const char *path, const char *text) { (void)u; (void)path; (void)text; g_wr++; return true; }
static u32 fk_wall(void *u) { (void)u; return 1764763200u; }
static const struct omcid_soe_hooks FK = { NULL, fk_read, fk_write, fk_wall };

static char g_doc[2048];
static const char *doc(void)
{
	struct omcid_rbjson j;
	strbuf sb;
	sb_init(&sb, g_doc, sizeof g_doc);
	sb_putc(&sb, '{');
	omcid_soe_render(omcid_rbjson_init(&j, &sb, false));
	sb_putc(&sb, '}');
	(void)sb_ok(&sb);
	return g_doc;
}

static void t_soe_status(void)
{
	omcid_soe_hooks_set(&FK);
	g_rec = "soe1 FHTT 1 1 1764000000\n";
	g_alarm = "start_offset_mode=auto\nstart_offset_enable=1\nallocations_lost=24\n";
	omcid_soe_start("", true);
	expect(strstr(doc(), "\"source\":\"hint\",\"start\":1,") && strstr(g_doc, "\"record\":{\"olt_vendor\":\"FHTT\",\"hint\":1,"
	       "\"maker_default\":1}") && strstr(g_doc, "\"learn\":true"), "soe status: a hint for the last OLT chose the start");
	omcid_soe_start("header", true);
	expect(strstr(doc(), "\"source\":\"owner\",\"start\":null") != NULL, "soe status: the owner's setting wins");
	omcid_soe_start("", false);
	expect(strstr(doc(), "\"source\":\"auto\",\"start\":null") && strstr(g_doc, "\"learn\":false"),
	       "soe status: learning off -> auto from 0");
	g_rec = "soe1 FHTT - 1 1764000000\n";
	omcid_soe_start("", true);
	expect(strstr(doc(), "\"source\":\"maker_default\",\"start\":1") != NULL, "soe status: the maker's default when no hint");
	g_rec = NULL;
	omcid_soe_start("", true);
	expect(strstr(doc(), "\"source\":\"auto\"") && strstr(g_doc, "\"record\":null"), "soe status: no record -> auto, record null");
	/* the keeper with no OLT-G named: 1,000 ticks, no write */
	g_wr = 0;
	g_rec = "soe1 FHTT 1 1 1764000000\n";
	omcid_soe_start("", true);
	for (u32 t = 1; t <= 1000u; t++)
		omcid_soe_tick(t * 1000u);
	expect(g_wr == 0 && omcid_soe_writes() == 0, "soe keeper: 1,000 ticks with nothing changing write nothing");
	omcid_soe_hooks_set(NULL);
}
OMCID_UTEST(t_soe_status);
