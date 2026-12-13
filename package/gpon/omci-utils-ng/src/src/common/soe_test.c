/* SPDX-License-Identifier: GPL-2.0-only */
/*@ soe_test.c — W1447 part USO: the upstream grant scheme's starting point (omng_soe.h). `make test-soe`: host (ASan/UBSan) + MIPS.
 *   P  the precedence, 16 combinations (owner set / not × learn on / off × a hint for the kept maker / none × a maker default /
 *      none), and a record of another maker than the kept OLT's (never applied)
 *   D  the drop rules: (i) the OLT-G names another maker -> the hint deleted; (ii) the driver applies the other value -> the hint
 *      follows; (iii) refused grants climbing OMNG_SOE_DROP_MIN minutes with no change -> the hint deleted (and a maker default
 *      refused), not one minute earlier, and only for a start the hint / default chose
 *   W  nothing written when nothing changes: 1,000 ticks, one write (the first contact) at most
 *   S  the OLT swap: a hint of maker A, OLT-G B -> deleted; the flag then follows auto's application
 *   B  the boot step on a fake driver (start_offset_mode + a gtc_alarm the fake's 1 s tick updates): the starting flag set before
 *      ranging, `auto` written last (re-armed); a flag that never shows: `auto` all the same; a refused write
 *   R  the record's text form round-trips; a malformed line reads as none; the kept OLT record's maker */
#include "base/base.h"
#include <stdio.h>
#include <string.h>
#include "omng_soe.h"

static u32 g_fail, g_n;
static void expect(bool c, const char *what)
{
	g_n++;
	if (!c) {
		g_fail++;
		printf("FAIL %s\n", what);
	}
}

static struct omng_soe_rec rec(const char *maker, s8 hint, s8 dflt)
{
	struct omng_soe_rec r;
	memset(&r, 0, sizeof r);
	r.have = true;
	snprintf(r.maker, sizeof r.maker, "%s", maker);
	r.hint = hint;
	r.dflt = dflt;
	return r;
}

static void t_precedence(void)
{
	struct omng_soe_choice c;
	u32 cases = 0;
	for (int owner = 0; owner < 2; owner++)
		for (int learn = 0; learn < 2; learn++)
			for (int hint = 0; hint < 2; hint++)
				for (int dflt = 0; dflt < 2; dflt++) {
					struct omng_soe_rec r = rec("FHTT", hint ? 1 : -1, dflt ? 0 : -1);
					u8 want;
					s8 start;
					char what[160];
					omng_soe_choose(owner ? "zero" : "", learn, &r, "FHTT", &c);
					want = owner ? OMNG_SOE_SRC_OWNER : !learn ? OMNG_SOE_SRC_AUTO : hint ? OMNG_SOE_SRC_HINT :
					       dflt ? OMNG_SOE_SRC_MAKER : OMNG_SOE_SRC_AUTO;
					start = want == OMNG_SOE_SRC_HINT ? 1 : want == OMNG_SOE_SRC_MAKER ? 0 : -1;
					snprintf(what, sizeof what, "P owner %d learn %d hint %d default %d -> %s, start %d, mode %s", owner,
						 learn, hint, dflt, omng_soe_src_word[want], start, owner ? "zero" : "auto");
					expect(c.src == want && c.start == start && !strcmp(c.mode, owner ? "zero" : "auto") && c.why[0], what);
					cases++;
				}
	expect(cases == 16, "P 16 combinations");
	{
		struct omng_soe_rec r = rec("HWTC", 1, 1);
		omng_soe_choose("", true, &r, "FHTT", &c);
		expect(c.src == OMNG_SOE_SRC_AUTO && c.start == -1, "P a record of another maker than the kept OLT's is never applied");
		omng_soe_choose("", true, &r, "", &c);
		expect(c.src == OMNG_SOE_SRC_HINT && c.start == 1, "P no kept OLT: the record speaks for the last OLT served");
		r.dflt = 2;
		r.hint = -1;
		omng_soe_choose("", true, &r, "HWTC", &c);
		expect(c.src == OMNG_SOE_SRC_AUTO, "P a maker default refused on this line (x) is not applied");
		omng_soe_choose("", true, NULL, "", &c);
		expect(c.src == OMNG_SOE_SRC_AUTO && c.start == -1, "P no record: auto from 0 (today's behaviour)");
	}
}

static struct omng_soe_obs obs(s8 flag, const char *mode, u64 lost, const char *olt)
{
	struct omng_soe_obs o;
	memset(&o, 0, sizeof o);
	o.valid = true;
	o.flag = flag;
	snprintf(o.mode, sizeof o.mode, "%s", mode);
	o.lost = lost;
	snprintf(o.olt, sizeof o.olt, "%s", olt);
	return o;
}

static void t_drops(void)
{
	struct omng_soe_keep k;
	struct omng_soe_rec r;
	struct omng_soe_obs o;
	u32 writes = 0, t;
	/* (i) the OLT swap: a hint for FHTT, OLT-G HWTC */
	r = rec("FHTT", 1, 1);
	omng_soe_keep_init(&k, OMNG_SOE_SRC_HINT);
	o = obs(1, "auto", 0, "HWTC");
	expect(omng_soe_keep_step(&k, &o, -1, 10, 1000, &r) && !strcmp(r.maker, "HWTC") && r.hint == -1 && r.dflt == -1,
	       "D(i) S the OLT-G names another maker: the hint is deleted, the record speaks for the new maker");
	/* ... the flag then follows auto's application: auto writes 0 -> the new hint 0 */
	o = obs(0, "auto", 5, "HWTC");
	expect(omng_soe_keep_step(&k, &o, -1, 11, 1001, &r) && r.hint == 0, "S then auto applies 0: the hint follows it (0)");
	/* (ii) the driver applies the other value */
	r = rec("FHTT", 0, -1);
	omng_soe_keep_init(&k, OMNG_SOE_SRC_HINT);
	o = obs(0, "auto", 0, "FHTT");
	expect(!omng_soe_keep_step(&k, &o, -1, 10, 1000, &r), "D(ii) the first observation writes nothing");
	o = obs(1, "auto", 30, "FHTT");
	expect(omng_soe_keep_step(&k, &o, -1, 11, 1001, &r) && r.hint == 1, "D(ii) auto applies 1: the hint follows it");
	/* a forced mode (the owner's header / zero) teaches nothing */
	omng_soe_keep_init(&k, OMNG_SOE_SRC_AUTO);
	r = rec("FHTT", -1, -1);
	o = obs(0, "header", 0, "FHTT");
	(void)omng_soe_keep_step(&k, &o, -1, 10, 1000, &r);
	o = obs(1, "header", 0, "FHTT");
	expect(!omng_soe_keep_step(&k, &o, -1, 11, 1001, &r) && r.hint == -1, "D a forced mode's change is not learned");
	/* (iii) refused grants climbing, no change of the flag: deleted after OMNG_SOE_DROP_MIN minutes, not one earlier */
	r = rec("FHTT", 1, -1);
	omng_soe_keep_init(&k, OMNG_SOE_SRC_HINT);
	for (t = 0; t <= 60u * OMNG_SOE_DROP_MIN; t++) {
		o = obs(1, "auto", (u64)t * 2u, "FHTT");
		if (omng_soe_keep_step(&k, &o, -1, t, 2000 + t, &r))
			writes++;
		if (t == 60u * OMNG_SOE_DROP_MIN - 1u)
			expect(r.hint == 1, "D(iii) not dropped a minute before the bound");
	}
	expect(r.hint == -1 && writes == 1 && k.dropped, "D(iii) refused grants climbing ten minutes with no application: the hint "
	       "is deleted (one write)");
	/* (iii) for a maker default: refused on this line */
	r = rec("FHTT", -1, 1);
	omng_soe_keep_init(&k, OMNG_SOE_SRC_MAKER);
	for (t = 0; t <= 60u * OMNG_SOE_DROP_MIN; t++) {
		o = obs(1, "auto", (u64)t, "FHTT");
		(void)omng_soe_keep_step(&k, &o, 1, t, 3000 + t, &r);
	}
	expect(r.dflt == 2, "D(iii) a maker default that keeps grants refused is marked refused on this line (x)");
	/* (iii) not for a start auto chose, nor when grants stop being refused */
	r = rec("FHTT", 1, -1);
	omng_soe_keep_init(&k, OMNG_SOE_SRC_AUTO);
	for (t = 0; t <= 60u * OMNG_SOE_DROP_MIN; t++) {
		o = obs(1, "auto", (u64)t, "FHTT");
		(void)omng_soe_keep_step(&k, &o, -1, t, 4000 + t, &r);
	}
	expect(r.hint == 1, "D(iii) a start auto chose drops nothing");
	r = rec("FHTT", 1, -1);
	omng_soe_keep_init(&k, OMNG_SOE_SRC_HINT);
	for (t = 0; t <= 2u * 60u * OMNG_SOE_DROP_MIN; t++) {
		o = obs(1, "auto", t < 300 ? (u64)t : 300u, "FHTT");   /* refusals stop after 5 minutes */
		(void)omng_soe_keep_step(&k, &o, -1, t, 5000 + t, &r);
	}
	expect(r.hint == 1, "D(iii) refusals that stop: the hint stays");
}

static void t_writes(void)
{
	struct omng_soe_keep k;
	struct omng_soe_rec r;
	struct omng_soe_obs o;
	u32 writes = 0;
	memset(&r, 0, sizeof r);
	omng_soe_keep_init(&k, OMNG_SOE_SRC_AUTO);
	for (u32 t = 0; t < 1000u; t++) {
		o = obs(1, "auto", 1000u, "FHTT");
		if (omng_soe_keep_step(&k, &o, 1, t, 9000 + t, &r))
			writes++;
	}
	expect(writes == 1 && r.have && r.dflt == 1, "W 1,000 ticks with nothing changing: one write (the first contact), then none");
	writes = 0;
	for (u32 t = 1000; t < 2000u; t++) {
		o = obs(1, "auto", 1000u, "FHTT");
		if (omng_soe_keep_step(&k, &o, 1, t, 9000 + t, &r))
			writes++;
	}
	expect(writes == 0, "W the next 1,000: no write");
}

/* the fake driver: start_offset_mode, the flag its 1 s tick sets (outside O5, as ploam_start_offset_tick), gtc_alarm */
struct fk {
	char mode[8];
	s8 flag;
	bool never;       /* the flag never moves (no tick) */
	bool refuse;      /* the parameter refuses every write */
	char log[256];
	u32 slept;
};
static bool fk_write(void *u, const char *path, const char *v)
{
	struct fk *f = u;
	(void)path;
	if (f->refuse)
		return false;
	snprintf(f->mode, sizeof f->mode, "%s", v);
	strncat(f->log, v, sizeof f->log - strlen(f->log) - 2);
	strcat(f->log, ";");
	return true;
}
static bool fk_read(void *u, const char *path, char *out, u32 cap)
{
	struct fk *f = u;
	(void)path;
	snprintf(out, cap, "alarm=0\nstart_offset_mode=%s\nstart_offset_enable=%d\nallocations_lost=0\n", f->mode, f->flag);
	return true;
}
static void fk_sleep(void *u, u32 ms)
{
	struct fk *f = u;
	f->slept += ms;
	if (!f->never && f->slept >= 1000u && (!strcmp(f->mode, "header") || !strcmp(f->mode, "zero")))
		f->flag = !strcmp(f->mode, "header") ? 1 : 0;   /* (the driver's next COUNTER tick, outside O5) */
}

static void t_boot(void)
{
	struct fk f;
	struct omng_soe_io io = { &f, fk_write, fk_read, fk_sleep };
	char why[160];
	int rc;
	memset(&f, 0, sizeof f);
	snprintf(f.mode, sizeof f.mode, "off");
	rc = omng_soe_apply_start(&io, "param", "alarm", 1, 3000u, why, sizeof why);
	expect(rc == 1 && f.flag == 1 && !strcmp(f.log, "header;auto;") && !strcmp(f.mode, "auto"),
	       "B the hint applied before ranging: header written, the flag set at the driver's tick, then auto (re-armed)");
	memset(&f, 0, sizeof f);
	f.never = true;
	rc = omng_soe_apply_start(&io, "param", "alarm", 1, 3000u, why, sizeof why);
	expect(rc == 0 && !strcmp(f.log, "header;auto;") && f.slept == 3000u, "B a flag that never shows: auto all the same after 3 s");
	memset(&f, 0, sizeof f);
	f.refuse = true;
	rc = omng_soe_apply_start(&io, "param", "alarm", 0, 3000u, why, sizeof why);
	expect(rc == -1 && why[0], "B a refused write: said, nothing pinned");
}

static void t_record(void)
{
	struct omng_soe_rec r = rec("FHTT", 1, 2), back;
	char line[OMNG_SOE_REC_MAX], m[5];
	r.when = 1764763200u;
	expect(omng_soe_rec_format(&r, line, sizeof line) && !strcmp(line, "soe1 FHTT 1 x 1764763200\n") &&
	       omng_soe_rec_parse(line, &back) && back.hint == 1 && back.dflt == 2 && !strcmp(back.maker, "FHTT"),
	       "R the record round-trips");
	expect(!omng_soe_rec_parse("soe1 FH 1 - 5\n", &back) && !omng_soe_rec_parse("soe2 FHTT 1 - 5\n", &back) &&
	       !omng_soe_rec_parse("soe1 FHTT 7 - 5\n", &back) && !back.have, "R a malformed record reads as none");
	expect(omng_soe_kept_maker("46485454000000000000000000000000000 olt_g", m) == false, "R a kept line of the wrong length");
	expect(omng_soe_kept_maker("464854542020202020202020202020202020 olt_g\n", m) && !strcmp(m, "FHTT"),
	       "R the kept OLT record's maker");
}

int main(void)
{
	t_precedence();
	t_drops();
	t_writes();
	t_boot();
	t_record();
	printf("soe_test: %u checks, %u failed\n", (unsigned)g_n, (unsigned)g_fail);
	return g_fail ? 1 : 0;
}
