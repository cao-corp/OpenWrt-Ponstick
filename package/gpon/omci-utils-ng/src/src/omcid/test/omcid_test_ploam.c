/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_ploam.c — the PLOAM state change (driver event 3) arms of stock2's event_cb case 2 (TASKS #375, whole-binary
 * coverage wave slice S1, 2026-10-15): the O7 (emergency stop) entry timer -> ploam_emergency_stop_state(1) after 2 s
 * (0x406768 -> 0x4066e4), the O7 leave -> ploam_emergency_stop_state(0) (@0x408992), OMCID-FIX(o7 timer on leave), and
 * the latch (api+15185) that makes an equal state a no-op. OMCID-FIX(o7 latch not in the env) (TASKS #632 (b)): the value goes
 * to the equipment group's estop_set hook (the daemon: OUR file omng_estop.h OMNG_ESTOP_PATH), never an env write — this
 * recorder stands for that hook; the file itself is cb_envsync_test.py's (estop cases). The leaving-O5 ME 310 walk (0x406450 -> mcc_port_reset) is
 * tested with the MCC fixtures in omcid_test_mcast.c (t_mcc_ploam_leave_o5). The event goes through the alarm group's
 * driver-event switch exactly as the daemon's loop hands it (omcid_alarm_onu_event, id 3, payload {current, previous, ms}). */
#include "omcid_test.h"
#include "omcid_alarm.h"
#include "omcid_equip.h"
#include "str/str.h"
#include <string.h>

static struct { u32 n; char value[8]; int fail; } E;

static int p_estop_set(void *user, u8 state)
{
	(void)user;
	E.n++;
	strlcpy(E.value, state ? "1" : "0", sizeof E.value);
	return E.fail;
}

static void ev3(struct omci_ctx *ctx, u32 cur, u32 prev)
{
	u8 b[12];
	u32 w[3] = { cur, prev, 1234 };
	for (u32 i = 0; i < 3; i++) {
		b[i * 4] = (u8)(w[i] >> 24); b[i * 4 + 1] = (u8)(w[i] >> 16);
		b[i * 4 + 2] = (u8)(w[i] >> 8); b[i * 4 + 3] = (u8)w[i];
	}
	expect(omcid_alarm_onu_event(ctx, OMCID_ONU_EV_PLOAM_STATE, b, sizeof b) == 1, "ploam: event 3 consumed");
}

static void t_ploam_emergency_stop(void)
{
	static struct mib mib;
	static struct omci_ctx ctx;
	static struct cap cap;
	struct omcid_equip_hooks h;
	mib_init(&mib);                    /* the alarm group's reset with ctx NULL: no O7 timer pending */
	cap_ctx(&ctx, &mib, &cap);
	memset(&h, 0, sizeof h);
	h.estop_set = p_estop_set;
	omcid_equip_hooks_set(&h);
	memset(&E, 0, sizeof E);
	ctx.run.emerg_stop = 0;
	omcid_alarm_tick(&ctx, 10000);

	/* O5 -> O7 (the OLT's Disable_Serial_Number): nothing yet, a 2-s timer */
	ev3(&ctx, 7, 5);
	expect(E.n == 0 && omcid_alarm_next_deadline() == 12000, "ploam O7 entry: no write yet, the timer due in 2000 ms (@0x40897a)");
	omcid_alarm_tick(&ctx, 11999);
	expect(E.n == 0, "ploam O7: nothing before 2 s");
	omcid_alarm_tick(&ctx, 12000);
	expect(E.n == 1 && str_eq(E.value, "1") && ctx.run.emerg_stop == 1,
	       "ploam O7 timer: the latch stored 1 (stock2: fw_setenv ploam_emergency_stop_state 1), set (0x406768 -> 0x4066e4)");
	expect(omcid_alarm_next_deadline() == 0, "ploam O7 timer: one-shot (nothing pending)");
	omcid_alarm_tick(&ctx, 20000);
	expect(E.n == 1, "ploam O7 timer: fires once");

	/* O7 -> O2 (Enable_Serial_Number): the state written back to 0 at once */
	ev3(&ctx, 2, 7);
	expect(E.n == 2 && str_eq(E.value, "0") && ctx.run.emerg_stop == 0, "ploam O7 leave: 0 stored (@0x408992)");
	ev3(&ctx, 2, 7);
	expect(E.n == 2, "ploam O7 leave: the latch already 0 -> no write (@0x4066fe)");

	/*@ O7 entry from O0 (the boot's own report): no timer (@0x408932) */
	ev3(&ctx, 7, 0);
	omcid_alarm_tick(&ctx, 30000);
	expect(E.n == 2, "ploam O7 entered from O0: no timer, no write");

	/*@ OMCID-FIX(o7 timer on leave): O7 entered and left inside 2 s — stock2's timer would still write 1 after the 0 */
	ctx.run.emerg_stop = 1;            /* the boot found the unit disabled */
	ev3(&ctx, 7, 1);
	omcid_alarm_tick(&ctx, 31000);
	ev3(&ctx, 2, 7);
	expect(E.n == 3 && str_eq(E.value, "0") && ctx.run.emerg_stop == 0, "ploam O7 leave inside 2 s: 0 written");
	omcid_alarm_tick(&ctx, 40000);
	expect(E.n == 3 && ctx.run.emerg_stop == 0, "ploam OMCID-FIX(o7 timer on leave): the dropped timer writes nothing later");

	/*@ a failed store leaves the latch unchanged (@0x406722 -> -1) */
	E.fail = -1;
	ev3(&ctx, 7, 2);
	omcid_alarm_tick(&ctx, 50000);
	expect(E.n == 4 && ctx.run.emerg_stop == 0, "ploam: the store failed -> the latch stays 0");
	E.fail = 0;
	/* other transitions write nothing */
	ev3(&ctx, 5, 4);
	ev3(&ctx, 1, 5);
	expect(E.n == 4, "ploam: O4->O5, O5->O1 store nothing");
	{
		u8 b[4] = { 0, 0, 0, 7 };
		expect(omcid_alarm_onu_event(&ctx, OMCID_ONU_EV_PLOAM_STATE, b, 4) == 1 && E.n == 4,
		       "ploam: a short payload is consumed and ignored");
	}
	omcid_equip_hooks_set(NULL);
	expect(mib.lock.depth == 0, "ploam: no MIB lock left held");
}
OMCID_UTEST(t_ploam_emergency_stop);
