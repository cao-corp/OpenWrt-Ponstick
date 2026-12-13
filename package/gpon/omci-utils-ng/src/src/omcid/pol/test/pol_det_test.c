/* SPDX-License-Identifier: GPL-2.0-only */
/*@ pol_det_test.c — TASKS #632 N2.7 (DESIGN_N2_POLICY_STAGE.md §3.8; W828): THE ENGINE'S DETECTORS inside omcid (pol_det.h), on
 * the scenarios omci_ngd's ngd_test drove through the stats page until N2.7 (t_engine_aim's refusal signatures, silences, O5
 * silences; t_engine's provisioning after a MIB reset) — now on OMCI frames and answers, on a fake clock. Host ASan/UBSan + MIPS.
 * rc 0 all pass, 1 a failure. */
#include "pol_det.h"
#include "omcid_facts.h"
#include "omcid_rbjson.h"
#include "str/str.h"
#include <string.h>

#if defined(__mips__)
#define SAY(fmt, ...) dprintf(2, fmt, ##__VA_ARGS__)
#else
#include <stdio.h>
#define SAY(fmt, ...) fprintf(stderr, fmt, ##__VA_ARGS__)
#endif

static int fails, checks;
static void expect(int cond, const char *name)
{
	checks++;
	if (!cond) {
		fails++;
		SAY("FAIL %s\n", name);
	}
}

static u16 tci = 0x100;

/* a downstream request (AR) of `action` on (cls, inst), baseline (ext false) or extended */
static u32 req(u8 *m, u8 action, u16 cls, u16 inst, bool ext)
{
	memset(m, 0, 48);
	m[0] = (u8)(tci >> 8);
	m[1] = (u8)tci++;
	m[2] = (u8)(0x40u | action);
	m[3] = ext ? 0x0B : 0x0A;
	m[4] = (u8)(cls >> 8);
	m[5] = (u8)cls;
	m[6] = (u8)(inst >> 8);
	m[7] = (u8)inst;
	return ext ? 12u : 44u;
}

/* an upstream answer (AK) of `action` on (cls, inst) with result r */
static u32 ans(u8 *m, u8 action, u16 cls, u16 inst, u8 r, bool ext)
{
	u32 n = req(m, action, cls, inst, ext);
	m[2] = (u8)(0x20u | action);
	m[ext ? 10 : 8] = r;
	return ext ? 13u : n;
}

static u32 rx(struct pol_det *d, u8 action, u16 cls, u64 now)
{
	u8 m[48];
	u32 n = req(m, action, cls, 0, false);
	return pol_det_rx(d, m, n, now);
}

static bool tx(struct pol_det *d, u8 action, u16 cls, u8 r, struct pol_det_refusal *o)
{
	u8 m[48];
	u32 n = ans(m, action, cls, 1, r, false);
	return pol_det_tx(d, m, n, o);
}

static void t_refused(void)
{
	struct pol_det d;
	struct pol_det_refusal r;
	u8 m[48];
	u32 k;
	pol_det_init(&d);
	expect(tx(&d, 18, 247, 5, &r) && r.fresh && r.cls == 247 && r.inst == 1 && r.action == 18 && r.result == 5,
	       "refused: the OLT's periodic Test of ME 247, refused 5: fresh");
	expect(tx(&d, 18, 247, 5, &r) && !r.fresh, "refused: the same Test, the same answer: not fresh");
	expect(tx(&d, 4, 65000, 4, &r) && r.fresh, "refused: another class: fresh");
	expect(tx(&d, 18, 247, 3, &r) && r.fresh, "refused: another result: fresh");
	expect(!tx(&d, 9, 300, 0, &r) && !tx(&d, 9, 301, 6, &r), "refused: success and busy are no refusal");
	/* a downstream answer, a request, a notification, another device id, a message too short: none */
	k = req(m, 9, 84, 0, false);
	m[8] = 4;
	expect(!pol_det_tx(&d, m, k, &r), "refused: a request (AR) is not an answer");
	k = ans(m, 9, 84, 0, 4, false);
	m[2] |= 0x40u;                                     /* AR and AK both set: omio_count takes it as a request */
	expect(!pol_det_tx(&d, m, k, &r), "refused: AR + AK is a request, not an answer");
	k = ans(m, 16, 84, 0, 4, false);                   /* action 16 (alarm): no result byte */
	expect(!pol_det_tx(&d, m, k, &r), "refused: an action without a result byte");
	k = ans(m, 8, 84, 0, 4, false);
	m[3] = 0x0C;
	expect(!pol_det_tx(&d, m, k, &r), "refused: another device id");
	expect(!pol_det_tx(&d, m, 7, &r), "refused: too short");
	/* extended: the result at byte 10 */
	k = ans(m, 8, 171, 0, 3, true);
	expect(pol_det_tx(&d, m, k, &r) && r.fresh && r.result == 3 && r.cls == 171, "refused: an extended answer's result");
	k = ans(m, 8, 171, 0, 3, true);
	expect(pol_det_tx(&d, m, 10, &r) == false, "refused: an extended answer cut before its result");
	/* the set is per cycle: the OLT's MIB reset makes every refusal news again */
	expect(rx(&d, 15, 2, 1000) & POL_DET_RESET, "refused: the OLT's MIB reset (ME 2, action 15)");
	expect(tx(&d, 18, 247, 5, &r) && r.fresh, "refused: a MIB reset forgets the signatures");
	/* a full set: every refusal counts as fresh (cannot tell) */
	for (k = 0; k < POL_DET_SIG_N + 2u; k++)
		(void)tx(&d, 9, (u16)(1000 + k), 4, &r);
	expect(d.nsig == POL_DET_SIG_N && tx(&d, 18, 247, 5, &r) && r.fresh, "refused: a full signature set counts every refusal as fresh");
	expect(d.n_refused == 7u + POL_DET_SIG_N + 2u, "refused: every refusal counted");
}

static void t_stall(void)
{
	struct pol_det d;
	bool routine = false;
	u64 t;
	/* the provider never sent anything: no silence to report */
	pol_det_init(&d);
	expect(pol_det_tick(&d, 1000000, 15000, &routine) == 0 && pol_det_next(&d, 15000) == 0, "stall: no message, no stall");
	/* a silence after only looking: a stall (not routine), once */
	rx(&d, 15, 2, 1000);                               /* reset */
	rx(&d, 13, 2, 2000);                               /* MIB upload */
	for (t = 0; t < 40; t++) rx(&d, 14, 2, 3000 + t);  /* upload next */
	expect(pol_det_next(&d, 15000) == 3039 + 15000 && pol_det_next(&d, 0xffffffffu - 4000u) == 3039 + POL_DET_STALL_MS,
	       "stall: the next due time: the set-up's quiet time, else the silence's");
	expect(!(pol_det_tick(&d, 3039 + POL_DET_STALL_MS - 1, 0xffffffffu, &routine) & POL_DET_STALL), "stall: not before 70 s");
	expect((pol_det_tick(&d, 3039 + POL_DET_STALL_MS, 0xffffffffu, &routine) & POL_DET_STALL) && !routine,
	       "stall: a silence after only looking is a stall");
	expect(!(pol_det_tick(&d, 900000, 0xffffffffu, &routine) & POL_DET_STALL), "stall: once per silence");
	/* the provider sets the service up (GEM ports, bridge ports), then polls: routine silences */
	for (t = 0; t < 30; t++) rx(&d, 4, (u16)(t < 2 ? 268 : t < 6 ? 47 : 84), 200000 + t);
	expect((pol_det_tick(&d, 200029 + POL_DET_STALL_MS, 0xffffffffu, &routine) & POL_DET_STALL) && routine,
	       "stall: a silence after the set-up is routine");
	rx(&d, 9, 256, 500000);                            /* a poll (Get) */
	expect((pol_det_tick(&d, 500000 + POL_DET_STALL_MS, 0xffffffffu, &routine) & POL_DET_STALL) && routine,
	       "stall: polls after the set-up stay routine");
	/* a new cycle's MIB upload: no Create since the mark -> not routine although services were created before */
	rx(&d, 13, 2, 2000000);
	rx(&d, 9, 256, 2002000);
	expect((pol_det_tick(&d, 2002000 + POL_DET_STALL_MS, 0xffffffffu, &routine) & POL_DET_STALL) && !routine,
	       "stall: no Create since the last MIB upload is a stall");
	/* Creates since the upload, but no GEM / bridge port ever: not routine (the diagnosis's counter fallback) */
	pol_det_init(&d);
	rx(&d, 13, 2, 1000);
	for (t = 0; t < 3; t++) rx(&d, 4, 84, 2000 + t);
	expect((pol_det_tick(&d, 2002 + POL_DET_STALL_MS, 0xffffffffu, &routine) & POL_DET_STALL) && !routine,
	       "stall: no GEM / bridge port created is a stall");
	rx(&d, 4, 266, 3000);                              /* an interworking TP (ME 266) counts as a service */
	expect((pol_det_tick(&d, 3000 + POL_DET_STALL_MS, 0xffffffffu, &routine) & POL_DET_STALL) && routine,
	       "stall: ME 266 is a service");
	expect(d.n_stall == 2 && d.n_routine == 1, "stall: counted");
}

static void t_o5(void)
{
	struct pol_det d;
	bool routine;
	pol_det_init(&d);
	pol_det_ploam(&d, 5, 4, 1000);                     /* O5 entered */
	expect(pol_det_next(&d, 15000) == 1000 + POL_DET_STALL_MS, "o5: the check is a due time");
	expect(!(pol_det_tick(&d, 1000 + POL_DET_STALL_MS - 1, 15000, &routine) & POL_DET_STALL_O5) &&
	       (pol_det_tick(&d, 1000 + POL_DET_STALL_MS, 15000, &routine) & POL_DET_STALL_O5) && d.n_o5 == 1,
	       "o5: no message within 70 s of entering O5");
	expect(!(pol_det_tick(&d, 900000, 15000, &routine) & POL_DET_STALL_O5), "o5: once per entry");
	pol_det_ploam(&d, 5, 5, 1000000);                  /* no entry (5 -> 5) */
	expect(!d.o5_armed, "o5: staying in O5 is no entry");
	pol_det_ploam(&d, 1, 5, 1000500);
	pol_det_ploam(&d, 5, 1, 1001000);
	rx(&d, 9, 256, 1010000);                           /* the provider talks after the entry */
	expect(!d.o5_armed && !(pol_det_tick(&d, 1001000 + POL_DET_STALL_MS, 15000, &routine) & POL_DET_STALL_O5),
	       "o5: a message after the entry disarms it");
	pol_det_ploam(&d, 5, 2, 2000000);
	pol_det_ploam(&d, 3, 5, 2001000);
	expect(!d.o5_armed && !(pol_det_tick(&d, 2000000 + POL_DET_STALL_MS, 15000, &routine) & POL_DET_STALL_O5) && d.n_o5 == 1,
	       "o5: leaving O5 ends the check");
}

static void t_provisioned(void)
{
	struct pol_det d;
	bool routine;
	u8 m[48];
	u32 n;
	pol_det_init(&d);
	expect(!(pol_det_tick(&d, 100000, 15000, &routine) & POL_DET_PROVISIONED), "prov: nothing armed without a MIB reset");
	rx(&d, 15, 2, 700000);                             /* the OLT's MIB reset: armed */
	rx(&d, 13, 2, 701000);                             /* the upload began */
	expect(!(pol_det_tick(&d, 701000 + 14999, 15000, &routine) & POL_DET_PROVISIONED), "prov: the upload began");
	rx(&d, 4, 268, 710000);                            /* the provider sets up */
	expect(pol_det_next(&d, 15000) == 710000 + 15000, "prov: the quiet time's end is the next due time");
	expect(!(pol_det_tick(&d, 724999, 15000, &routine) & POL_DET_PROVISIONED) &&
	       (pol_det_tick(&d, 725000, 15000, &routine) & POL_DET_PROVISIONED), "prov: provisioned after 15 s of quiet");
	expect(!(pol_det_tick(&d, 800000, 15000, &routine) & POL_DET_PROVISIONED), "prov: once per MIB reset");
	/* a Set table holds it back; Gets do not */
	rx(&d, 15, 2, 900000);
	rx(&d, 14, 2, 901000);
	rx(&d, 29, 171, 913000);
	rx(&d, 9, 256, 920000);
	expect(!(pol_det_tick(&d, 927999, 15000, &routine) & POL_DET_PROVISIONED) &&
	       (pol_det_tick(&d, 928000, 15000, &routine) & POL_DET_PROVISIONED), "prov: Gets do not hold it back, a Set table does");
	/* no upload in the cycle: never — a MIB reset ANSWER (AK) starts no cycle, and an upload request of another class is no
	 * upload */
	rx(&d, 15, 2, 1000000);
	rx(&d, 8, 256, 1001000);
	rx(&d, 13, 84, 1002000);
	n = ans(m, 15, 2, 0, 0, false);
	expect(pol_det_rx(&d, m, n, 1003000) == 0, "prov: a MIB reset answer is not the OLT's reset");
	expect(!(pol_det_tick(&d, 2000000, 15000, &routine) & POL_DET_PROVISIONED) && d.cycles == 3,
	       "prov: no upload in this cycle, never");
	/* an EXTENDED MIB reset arms it too (OMCID-FIX recipe triggers extended: the same frame path) */
	n = req(m, 15, 2, 0, true);
	expect(pol_det_rx(&d, m, n, 3000000) & POL_DET_RESET, "prov: an extended MIB reset starts the cycle");
	rx(&d, 13, 2, 3001000);
	expect(pol_det_tick(&d, 3016000, 15000, &routine) & POL_DET_PROVISIONED, "prov: then provisioned");
	expect(d.cycles == 4 && d.n_provisioned == 3, "prov: counted");
}

/*@ omcid.json's detect object as omcid writes it: omcid_facts.c omcid_detect_render through the JSON builder (TASKS #658, W906
 * F10 / W907: pol_det_json, the text twin, is gone) */
static void detect_json(strbuf *sb, const struct pol_det *d)
{
	struct omcid_rbjson j;
	sb_putc(sb, '{');
	omcid_detect_render(omcid_rbjson_init(&j, sb, false), d);
	sb_putc(sb, '}');
}

static void t_json(void)
{
	struct pol_det d;
	char b[512];
	strbuf sb;
	pol_det_init(&d);
	sb_init(&sb, b, sizeof b);
	detect_json(&sb, &d);
	expect(sb_ok(&sb) && str_eq(b, "{\"down_seen\":false,\"cycles\":0,\"cycle\":\"none\",\"signatures\":0,\"provisioned\":0,"
					 "\"refused\":0,\"refused_fresh\":0,\"stalls\":0,\"stalls_routine\":0,\"o5_silences\":0}"),
	       "json: at start");
	rx(&d, 15, 2, 1000);
	rx(&d, 13, 2, 2000);
	sb_init(&sb, b, sizeof b);
	detect_json(&sb, &d);
	expect(strstr(b, "\"down_seen\":true,\"cycles\":1,\"cycle\":\"uploading\"") != NULL, "json: a cycle uploading");
	memset(&d, 0xff, sizeof d);
	d.down_seen = d.prov.armed = d.prov_fired = true;
	sb_init(&sb, b, sizeof b);
	detect_json(&sb, &d);
	expect(sb_ok(&sb), "json: the maximal object fits 512 bytes");
	SAY("pol_det_test: maximal detect %u bytes\n", sb.len);
}

/*@ TASKS #632 N2.7: the page's past (a downstream message ever, the provider's services) seeded once */
static void t_seed(void)
{
	struct pol_det d;
	bool routine = false;
	pol_det_init(&d);
	pol_det_seed(&d, false, 0, 5000);
	expect(!d.down_seen && pol_det_next(&d, 15000) == 0, "seed: a page that saw nothing seeds nothing");
	pol_det_seed(&d, true, 3, 5000);
	expect(d.down_seen && d.down_ms == 5000 && d.svc == 3, "seed: the page's downstream message and services");
	expect(!(pol_det_tick(&d, 5000 + POL_DET_STALL_MS - 1, 0xffffffffu, &routine) & POL_DET_STALL) &&
	       (pol_det_tick(&d, 5000 + POL_DET_STALL_MS, 0xffffffffu, &routine) & POL_DET_STALL),
	       "seed: the silence counts from the seed");
	pol_det_init(&d);
	rx(&d, 4, 268, 1000);
	rx(&d, 4, 47, 1001);
	pol_det_seed(&d, true, 2, 9000);
	expect(d.svc == 2 && d.down_ms == 1001, "seed: messages this omcid counted are not counted twice, its clock kept");
}

int main(void)
{
	t_seed();
	t_refused();
	t_stall();
	t_o5();
	t_provisioned();
	t_json();
	SAY("pol_det_test: %d checks, %d failures\n", checks, fails);
	return fails ? 1 : 0;
}
