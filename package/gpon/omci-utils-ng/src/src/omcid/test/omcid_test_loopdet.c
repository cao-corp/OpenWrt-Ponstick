/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_loopdet.c — ME 65528 ONU loop detection (TASKS #375, coverage ledger §0 item 6; stock2 init 0x427ebc,
 * update 0x428068, tbl_copy 0x427cf4, shutdown 0x427dd4, timers 0x427fac / 0x427ba8, the loop event 0x428318, the api
 * 0x443610 / 0x4436ac / 0x443808 / 0x43f91c). A fake clock drives the timers through the alarm group's tick. */
#include "omcid_test.h"
#include "omcid_loopdet.h"
#include "omcid_alarm.h"
#include "omcid_uni.h"
#include "omcid_table.h"
#include "base/base.h"
#include <errno.h>

static u64 g_t;
static u64 clk(void) { return g_t; }
/* the driver refuses this ioctl (0 = none): the recovery's UNI refresh made to fail for a reason the unit can have */
static u32 g_fail_cmd;
static int ld_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	int rc = cap_issue(ctx, cmd, data, size);
	return cmd == g_fail_cmd ? -EIO : rc;
}

static int find_from(const struct cap *c, u32 cmd, u32 from)
{
	for (u32 i = from; i < c->n; i++)
		if (c->ev[i].cmd == cmd)
			return (int)i;
	return -1;
}

/* Create content: attrs 1-5 (12 B) */
static void ld_content(u8 *c, u16 mgmt, u16 down, u16 freq, u16 rec)
{
	c[0] = 'A'; c[1] = 'B'; c[2] = 'C'; c[3] = 'D';
	set_be16(c + 4, mgmt); set_be16(c + 6, down); set_be16(c + 8, freq); set_be16(c + 10, rec);
}

static int set_row(struct omci_ctx *ctx, struct mib *mib, u16 tci, u8 idx, u16 uni, u16 sv, u16 cv)
{
	u8 rsp[OMCI_FRAME_MAX], c[9];
	struct omci_msg r;
	set_be16(c, 0x0400);
	c[2] = idx; set_be16(c + 3, uni); set_be16(c + 5, sv); set_be16(c + 7, cv);
	if (xfer(ctx, mib, tci, OMCI_ACT_SET, 65528, 0, c, 9, rsp, &r) != 0)
		return -1;
	return r.content[0];
}

static int set_u16(struct omci_ctx *ctx, struct mib *mib, u16 tci, u16 mask, u16 v)
{
	u8 rsp[OMCI_FRAME_MAX], c[4];
	struct omci_msg r;
	set_be16(c, mask); set_be16(c + 2, v);
	if (xfer(ctx, mib, tci, OMCI_ACT_SET, 65528, 0, c, 4, rsp, &r) != 0)
		return -1;
	return r.content[0];
}

static void t_loopdet(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[16], ev[4] = { 0, 0, 0, 0 };
	struct omci_msg r;
	struct me *me, *uni;
	bool on = false;
	int k;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	portmap_set(&ctx, OMCID_GPE_MAX_UNI, NULL);   /* the driver's map the loop event reads (omci_api_init_seq's) */
	cap.fake = true;
	ctx.dev_issue = ld_issue;
	ctx.run.now_ms = clk;
	g_t = 1000;
	/* the PPTP Ethernet UNI the rows point at: a bare record + map 27 index 0 (LAN 0 = uni2lan(0x0101)) */
	uni = mib_me_create(&mib, 11, 0x0101, NULL);
	expect(uni && omci_map_explicit(&ctx, OMCI_MAP_PPTPETHUNI, 0x0101, 0) == OMCI_API_SUCCESS,
	       "loopdet: UNI 0x0101 -> map 27 index 0");

	/*@ only instance 0 (@0x427edc: -12 -> the create worker's 3; OMCID-FIX(loopdet create inst): stock2 dies in its shutdown) */
	ld_content(c, 2, 1, 10, 3);
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x500, OMCI_ACT_CREATE, 65528, 1, c, 12, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       !mib_me_find(&mib, 65528, 1) && cap.total == 0, "loopdet: Create instance 1 -> 3, nothing issued");
	/* the create worker's validate comes first: instance 1 with Loop Det Mgmt 0 -> 3 + 0x4000 (the fuzzer: stock2 3 /
	 * 0x4000, ours used to answer 1 from the instance check) */
	ld_content(c, 0, 1, 10, 3);
	expect(xfer(&ctx, &mib, 0x4ff, OMCI_ACT_CREATE, 65528, 1, c, 12, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0x4000, "loopdet: Create instance 1, Loop Det Mgmt 0 -> 3 + 0x4000 (validate first)");
	/* an ENUM outside its code points -> the validate (exec mask) */
	ld_content(c, 3, 1, 10, 3);
	expect(xfer(&ctx, &mib, 0x501, OMCI_ACT_CREATE, 65528, 0, c, 12, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0x4000 && !mib_me_find(&mib, 65528, 0),
	       "loopdet: Create with Loop Det Mgmt 3 -> PARAM_ERR, exec 0x4000 (code points {2, 1} @0x47e190)");

	/* Create: no table leg (the set-by-create mask), the exception-ethertype row (PE 79 index 1 = 0xFFFA, size 2) */
	ld_content(c, 2, 1, 10, 3);
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x502, OMCI_ACT_CREATE, 65528, 0, c, 12, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "loopdet: Create instance 0 -> 0");
	expect(cap.n == 1 && cap.ev[0].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET && cap.ev[0].size == 18 &&
	       ev_tbl(&cap, 0)->id == 79 && ev_tbl(&cap, 0)->index == 1 && ev_tbl(&cap, 0)->instance == 0x3f &&
	       cap.ev[0].buf[16] == 0xff && cap.ev[0].buf[17] == 0xfa,
	       "loopdet: Create issues only the PE-79 row 1 = 0xFFFA write (16 + 2 B, @0x446850)");
	expect(omcid_loopdet_next_deadline() == 0, "loopdet: no row -> no timer");
	me = mib_me_find(&mib, 65528, 0);

	/* a row: the api update {LAN 0, enable, auto shutdown} after the exception setup, and a send timer (1000 / 10 ms) */
	cap.n = cap.total = 0;
	expect(set_row(&ctx, &mib, 0x503, 0, 0x0101, 100, 200) == OMCI_MR_OK, "loopdet: Set a Port/VLAN row -> 0");
	k = find_from(&cap, OMCID_IOC_LAN_LOOP_DETECTION_CFG_SET, 0);
	expect(k > 0 && cap.ev[k].size == 12 && ((const u32 *)cap.ev[k].buf)[0] == 0 && ((const u32 *)cap.ev[k].buf)[1] == 1 &&
	       ((const u32 *)cap.ev[k].buf)[2] == 1 && k == (int)cap.n - 1,
	       "loopdet: LOOP_DETECTION_CFG_SET {lan 0, enable 1, auto shutdown 1} (12 B) last, after the exception setup");
	expect(omcid_loopdet_next_deadline() == 1100, "loopdet: the send timer is due in 100 ms (1000 / frequency 10)");
	set_be16(c, 0x0400);
	expect(xfer(&ctx, &mib, 0x504, OMCI_ACT_GET, 65528, 0, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be32(r.content + 3) == 7, "loopdet: Get attr 6 -> the table size 7 (tbl_copy @0x427cf4)");

	/* the send timer: PACKET_SEND {lan 0, svlan 100, cvlan 200} (8 B), re-armed */
	cap.n = cap.total = 0;
	g_t = 1099;
	omcid_alarm_tick(&ctx, g_t);
	expect(cap.total == 0, "loopdet: nothing before the due time");
	g_t = 1100;
	omcid_alarm_tick(&ctx, g_t);
	expect(cap.n == 1 && cap.ev[0].cmd == OMCID_IOC_LAN_LOOP_DETECTION_PKT_SEND && cap.ev[0].size == 8 &&
	       ((const u32 *)cap.ev[0].buf)[0] == 0 && ((const u16 *)cap.ev[0].buf)[2] == 100 &&
	       ((const u16 *)cap.ev[0].buf)[3] == 200, "loopdet: PACKET_SEND {0, 100, 200} at the due time (@0x427fe8)");
	expect(omcid_loopdet_next_deadline() == 1200, "loopdet: re-armed for the next period (@0x428040)");

	/* bad rows: index 4 -> -7 (Set PARAM_ERR); an unknown UNI -> me_find's error */
	expect(set_row(&ctx, &mib, 0x505, 4, 0x0101, 1, 2) == OMCI_MR_PARAM_ERR, "loopdet: a row index 4 -> PARAM_ERR (@0x4280a0)");
	expect(set_row(&ctx, &mib, 0x506, 1, 0x0999, 1, 2) == OMCI_MR_PARAM_ERR, "loopdet: a row of a missing UNI -> PARAM_ERR");
	/* the same index overwrites in place */
	(void)set_row(&ctx, &mib, 0x507, 0, 0x0101, 101, 201);
	set_be16(c, 0x0400);
	expect(xfer(&ctx, &mib, 0x508, OMCI_ACT_GET, 65528, 0, c, 2, rsp, &r) == 0 && get_be32(r.content + 3) == 7,
	       "loopdet: index 0 again -> overwritten, still one row");

	/* the loop event (driver id 21, LAN 0): alarm 0 raised, the send timer gone, LAN 0 DISABLED, recovery in 3 s */
	cap.n = cap.total = 0;
	g_t = 2000;
	expect(omcid_alarm_onu_event(&ctx, OMCID_ONU_EV_LAN_LOOP_DETECT, ev, 4) == 1, "loopdet: event 21 consumed");
	k = find_from(&cap, OMCID_IOC_LAN_PORT_DISABLE, 0);
	expect(k >= 0 && cap.ev[k].size == 4 && *(const u32 *)cap.ev[k].buf == 0, "loopdet: FIO_LAN_PORT_DISABLE {0} (@0x428410)");
	expect(omcid_alarm_get(&ctx, me, 0, &on) == 0 && on, "loopdet: alarm 0 (the row index) raised (@0x4283ce)");
	expect(omcid_loopdet_next_deadline() == 5000, "loopdet: only the recovery timer is left (3 s, @0x428466)");
	/* another LAN's event: nothing */
	ev[3] = 1;
	cap.n = cap.total = 0;
	(void)omcid_alarm_onu_event(&ctx, OMCID_ONU_EV_LAN_LOOP_DETECT, ev, 4);
	expect(cap.total == 0, "loopdet: an event on another LAN port -> nothing");

	/*@ recovery with the UNI refresh failing: it stops there (`bnez s1` @0x427c10) — the alarm stays, nothing re-armed. The
	 * refresh fails because the driver refuses the LAN port's configuration read (until W906 it failed because this test had
	 * no driver port map, which the daemon always has) */
	g_t = 5000;
	g_fail_cmd = OMCID_IOC_LAN_PORT_CFG_GET;
	cap.n = cap.total = 0;
	omcid_alarm_tick(&ctx, g_t);
	g_fail_cmd = 0;
	expect(cap.n == 2 && cap.ev[0].cmd == OMCID_IOC_LAN_PORT_CAP_GET && cap.ev[1].cmd == OMCID_IOC_LAN_PORT_CFG_GET,
	       "loopdet: the recovery's UNI refresh stops at the refused LAN port configuration read");
	expect(omcid_alarm_get(&ctx, me, 0, &on) == 0 && on && omcid_loopdet_next_deadline() == 0,
	       "loopdet: recovery whose UNI refresh fails -> alarm kept, no timer");
	/* a second loop: the alarm already raised (me_alarm_set -> 0), the port disabled again, a new recovery timer */
	ev[3] = 0;
	cap.n = cap.total = 0;
	(void)omcid_alarm_onu_event(&ctx, OMCID_ONU_EV_LAN_LOOP_DETECT, ev, 4);
	expect(find_from(&cap, OMCID_IOC_LAN_PORT_DISABLE, 0) >= 0 && omcid_loopdet_next_deadline() == 8000,
	       "loopdet: the second loop -> port disabled, recovery due in 3 s");
	/* recovery with the UNI refresh succeeding (an inactive UNI: the refresh is the omci hook): the alarm cleared,
	 * sending re-armed (attr 2 != 0) */
	uni->flags |= OMCI_ME_F_INACTIVE;
	g_t = 8000;
	omcid_alarm_tick(&ctx, g_t);
	expect(omcid_alarm_get(&ctx, me, 0, &on) == 0 && !on, "loopdet: recovery clears alarm 0 (@0x427c6c)");
	expect(omcid_loopdet_next_deadline() == 8100, "loopdet: recovery re-arms the send timer (attr 2 != 0, @0x427cc0)");

	/* Loop Det Mgmt 1 (disabled): CFG_SET enable 0, the send timer removed */
	cap.n = cap.total = 0;
	expect(set_u16(&ctx, &mib, 0x509, 0x4000, 1) == OMCI_MR_OK, "loopdet: Set Loop Det Mgmt 1 -> 0");
	k = find_from(&cap, OMCID_IOC_LAN_LOOP_DETECTION_CFG_SET, 0);
	expect(k >= 0 && ((const u32 *)cap.ev[k].buf)[1] == 0 && ((const u32 *)cap.ev[k].buf)[2] == 1 &&
	       omcid_loopdet_next_deadline() == 0, "loopdet: disabled -> CFG_SET enable 0, no timer (@0x42829e)");

	/*@ frequency 100: 1000 / 100 = 10 ms -> the 50-ms floor (`slti a2,50` @0x42826e) */
	expect(set_u16(&ctx, &mib, 0x50c, 0x1000, 100) == OMCI_MR_OK && set_u16(&ctx, &mib, 0x50d, 0x4000, 2) == OMCI_MR_OK &&
	       omcid_loopdet_next_deadline() == g_t + 50, "loopdet: frequency 100 -> a 50-ms period (the floor)");
	(void)set_u16(&ctx, &mib, 0x50e, 0x4000, 1);
	(void)set_u16(&ctx, &mib, 0x50f, 0x1000, 10);

	/* Delete: the state and its timers are gone */
	expect(set_u16(&ctx, &mib, 0x50a, 0x4000, 2) == OMCI_MR_OK && omcid_loopdet_next_deadline() == 8100,
	       "loopdet: enabled again -> the timer re-armed");
	expect(xfer(&ctx, &mib, 0x50b, OMCI_ACT_DELETE, 65528, 0, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       !mib_me_find(&mib, 65528, 0) && omcid_loopdet_next_deadline() == 0, "loopdet: Delete -> no ME, no timer");
	cap.n = cap.total = 0;
	g_t = 20000;
	omcid_alarm_tick(&ctx, g_t);
	expect(cap.total == 0, "loopdet: nothing fires after the Delete");
}
OMCID_UTEST(t_loopdet);
