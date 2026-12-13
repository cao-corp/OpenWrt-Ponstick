/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_pots.c — ME 53 PPTP POTS UNI (TASKS #375, the coverage ledger's last DEFERRED group; stock2 record 0x46e170:
 * init 0x4225f8, shutdown 0x4223b0, validate 0x42259c, update 0x4223c8, Test 0x422380, hook state get 0x4224dc, the "pots_sd"
 * thread 0x4226d8 / its stop 0x422384) and the UNI-G update's POTS leg (@0x4248ee). Expected values derived by hand from the
 * decode in omcid_me_pots.c, not by running the code under test. A fake clock drives the ARC timer through the alarm tick. */
#include "omcid_test.h"
#include "omcid_pots.h"
#include "omcid_alarm.h"
#include "omcid_equip.h"
#include "omcid_uni.h"
#include "base/base.h"
#include <string.h>

static struct { u32 n; u8 f[4][OMCI_FRAME_MAX]; } pn;
static int pn_hook(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	(void)ctx;
	if (pn.n < 4)
		memcpy(pn.f[pn.n], frame, len < OMCI_FRAME_MAX ? len : OMCI_FRAME_MAX);
	pn.n++;
	return 0;
}

/* a Set of the ME 53 0x0601: mask + values -> result; *exec = the execution mask */
static u8 pset(struct omci_ctx *ctx, struct mib *mib, u16 mask, const u8 *v, u32 n, u16 *exec)
{
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	set_be16(c, mask);
	memcpy(c + 2, v, n);
	if (xfer(ctx, mib, 0x700, OMCI_ACT_SET, 53, 0x0601, c, 2 + n, rsp, &r) != 0)
		return 255;
	if (exec)
		*exec = get_be16(r.content + 3);
	return r.content[0];
}

static u8 pget1(struct omci_ctx *ctx, struct mib *mib, u8 attr)
{
	u8 rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	set_be16(c, (u16)(0x8000u >> (attr - 1u)));
	if (xfer(ctx, mib, 0x701, OMCI_ACT_GET, 53, 0x0601, c, 2, rsp, &r) != 0 || r.content[0] != 0)
		return 0xee;
	return r.content[3];
}

static void t_pots(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 img[OMCID_ME_DATA_MAX], v[4], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	struct me *me, *ug;
	u16 exec = 0;
	int err = 1;
	u64 t = 5000;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	omcid_omcc_version_set(0xA0);
	pn.n = 0;
	omcid_notify_hook_set(pn_hook);
	omcid_alarm_tick(&ctx, t);
	expect(omci_me_class_find(53) != NULL, "pots: class 53 is registered by a group (no longer the model fallback)");

	/*@ the template path (mib_me_create_ex = stock2 mib_me_create + init 0x4225f8 -> me_data_write): ARC 1, interval 2 ->
	 * the ARC timer armed for 2 minutes (update @0x4223f0 -> arc_interval_set) */
	memset(img, 0, sizeof img);
	img[3] = 1; img[4] = 2;
	me = mib_me_create_ex(&ctx, &mib, 53, 0x0601, OMCID_MECREATE_ACTIVE, img, &err);
	expect(me && err == 0 && cap.total == 0, "pots: template create of 53 0x0601 -> 0, no driver call");
	expect(omcid_alarm_next_deadline() == t + 120000u, "pots: ARC 1 / interval 2 -> the ARC timer due in 2 minutes");

	/* Get: attribute 10 (hook state, get hook 0x4224dc writes nothing) answers the stored byte */
	me->data[10] = 0;
	expect(pget1(&ctx, &mib, 10) == 0, "pots: Get hook state -> the stored 0");

	/* the validate 0x42259c: admin 2 at OMCC 0xA0 (no 0x300 support) -> 3, exec 0x8000; admin 3 -> refused always */
	v[0] = 2;
	expect(pset(&ctx, &mib, 0x8000, v, 1, &exec) == OMCI_MR_PARAM_ERR && exec == 0x8000 && me->data[0] == 0,
	       "pots: admin 2 at OMCC 0xA0 -> 3 + 0x8000, nothing stored");
	omcid_omcc_version_set(0xA2);   /* the equipment group's bit (0x4086a0) ... */
	ctx.omcc_mask = 0x200u;         /* ... and the ctx mirror the attribute validity reads (the daemon's omcid_omcc_set) */
	v[0] = 3;
	expect(pset(&ctx, &mib, 0x8000, v, 1, &exec) == OMCI_MR_PARAM_ERR && exec == 0x8000, "pots: admin 3 -> 3 + 0x8000");
	/* the Nominal feed voltage note (OMCC 0x300 only): a value other than 48 is logged, never refused */
	v[0] = 50;
	expect(pset(&ctx, &mib, 0x0010, v, 1, &exec) == OMCI_MR_OK && me->data[13] == 50, "pots: feed voltage 50 -> 0, stored");

	/*@ lock: the ADMIN_LOCK flag only (@0x422402); unlock clears it */
	v[0] = 1;
	expect(pset(&ctx, &mib, 0x8000, v, 1, &exec) == OMCI_MR_OK &&
	       omcid_pots_next_deadline() == 0, "pots: admin 1 -> locked flag, no shutdown step");
	v[0] = 0;
	expect(pset(&ctx, &mib, 0x8000, v, 1, &exec) == OMCI_MR_OK,
	       "pots: admin 0 -> flag cleared");

	/*@ shutting down (2, OMCC 0xA2): answered 0 with 2 stored; the "pots_sd" step then writes 1 (me_attr_write @0x422736):
	 * locked, and NO AVC — attribute 1 is an AVC attribute but the ME is locked by the time avc_send 0x40a0f0 looks */
	v[0] = 2;
	pn.n = 0;
	expect(pset(&ctx, &mib, 0x8000, v, 1, &exec) == OMCI_MR_OK && me->data[0] == 2 && omcid_pots_next_deadline() == 1,
	       "pots: admin 2 -> 0, stored, the shutdown step pending (due at once)");
	expect(pget1(&ctx, &mib, 1) == 2, "pots: before the step a Get reads 2");
	omcid_alarm_tick(&ctx, ++t);
	expect(me->data[0] == 1 && omcid_pots_next_deadline() == 0 && pn.n == 0,
	       "pots: the step -> admin 1, locked, no AVC, nothing pending");
	expect(pget1(&ctx, &mib, 1) == 1, "pots: a Get then reads 1");

	/*@ a pending step dropped by a later unlock (the thread stopped @0x422420 before anything else) */
	v[0] = 2;
	(void)pset(&ctx, &mib, 0x8000, v, 1, &exec);
	v[0] = 0;
	expect(pset(&ctx, &mib, 0x8000, v, 1, &exec) == OMCI_MR_OK && omcid_pots_next_deadline() == 0,
	       "pots: admin 0 while shutting down -> the step dropped");
	omcid_alarm_tick(&ctx, ++t);
	expect(me->data[0] == 0, "pots: ... and admin stays 0");
	/* the shutdown hook (0x4223b0) drops a pending step too */
	v[0] = 2;
	(void)pset(&ctx, &mib, 0x8000, v, 1, &exec);
	expect(mib_me_delete(&mib, 53, 0x0601) == OMCI_MR_OK && omcid_pots_next_deadline() == 0,
	       "pots: the ME deleted while shutting down -> nothing pending");
	me = mib_me_create_ex(&ctx, &mib, 53, 0x0601, OMCID_MECREATE_ACTIVE, img, &err);
	expect(me != NULL, "pots: re-created");

	/* ARC (the 0x3000 arm): ARC 0 drops the timer, ARC 1 with interval 0 arms none (1..254 only) */
	v[0] = 0; v[1] = 5;
	expect(pset(&ctx, &mib, 0x3000, v, 2, &exec) == OMCI_MR_OK && omcid_alarm_next_deadline() == 0, "pots: ARC 0 -> no ARC timer");
	v[0] = 1; v[1] = 3;
	expect(pset(&ctx, &mib, 0x3000, v, 2, &exec) == OMCI_MR_OK && omcid_alarm_next_deadline() == t + 180000u &&
	       me->data[3] == 1 && me->data[4] == 3, "pots: ARC 1 / interval 3 -> timer in 3 minutes, both stored");
	v[0] = 4;
	expect(pset(&ctx, &mib, 0x1000, v, 1, &exec) == OMCI_MR_OK && omcid_alarm_next_deadline() == t + 240000u,
	       "pots: the ARC interval alone (4) -> the timer re-armed for 4 minutes (mask 0x3000 covers attribute 4)");
	v[0] = 3;
	(void)pset(&ctx, &mib, 0x1000, v, 1, &exec);

	/*@ the UNI-G of the same instance (264 0x0601): unlock -> this ME refreshed (its ARC timer re-armed from now); lock ->
	 * the warning only (@0x424904) */
	ug = mib_me_create_ex(&ctx, &mib, 264, 0x0601, OMCID_MECREATE_ACTIVE, NULL, &err);
	expect(ug != NULL, "pots: UNI-G 0x0601");
	t += 60000;
	omcid_alarm_tick(&ctx, t);
	v[0] = 1;
	set_be16(img, 0x4000); img[2] = 1;
	expect(xfer(&ctx, &mib, 0x710, OMCI_ACT_SET, 264, 0x0601, img, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       omcid_alarm_next_deadline() == t - 60000 + 180000u, "pots: UNI-G lock -> the POTS UNI untouched (ARC timer as it was)");
	img[2] = 0;
	expect(xfer(&ctx, &mib, 0x711, OMCI_ACT_SET, 264, 0x0601, img, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       omcid_alarm_next_deadline() == t + 180000u, "pots: UNI-G unlock -> the POTS UNI refreshed (ARC re-armed from now)");

	/* Test (actions[18], 0x422380 = `jr ra; li v0,0`) -> result 0 */
	v[0] = 7;
	expect(xfer(&ctx, &mib, 0x720, OMCI_ACT_TEST, 53, 0x0601, v, 1, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "pots: Test -> 0");
	/* no Create / Delete in stock2's record (+0x598 / +0x5a0 empty) */
	expect(xfer(&ctx, &mib, 0x721, OMCI_ACT_DELETE, 53, 0x0601, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_NOT_SUPPORTED,
	       "pots: Delete -> 2 (not supported)");

	omcid_notify_hook_set(NULL);
	omcid_omcc_version_set(OMCID_OMCC_DEFAULT);
}
OMCID_UTEST(t_pots);
