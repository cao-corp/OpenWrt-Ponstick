/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_untag.h — the router's own discovery frames (TASKS #692, W1090; decision Q15 of
 * port_scoping/isp_compat/OMCI_ENGINE_DECISIONS_2026-11-03.md). PURE tier (host + mips).
 *
 * WHAT IT WATCHES: the router's DHCP (DISCOVER / REQUEST) and PPPoE discovery (PADI / PADR) frames as they enter the module's
 * Ethernet port, and the answers (DHCP OFFER / ACK / NAK, PPPoE PADO / PADS) the OLT side sends back to the router's MAC. The
 * frames reach omcid through the packet engine's exception path — the "exc" socket the multicast core reads IGMP from
 * (omcid_sys_mcc.c): while a watch is on, the DHCP and PPPoE-discovery exception bits are set on the exception profile the
 * router's LAN port is bound to (ingress) and on the GEM ports' (5, downstream ingress). The module never sends a discovery
 * frame of its own (Q15: its MAC would enter the OLT's and the operator's tables), and never sends one on: the socket layer
 * only observes.
 * DATA: the bit numbers (DHCP 20, PPPoE discovery 26 unicast / 13 broadcast) are the exception offsets the driver's
 * drv_onu_resource_gpe.h lists; the multicast core's IGMP bit 23 and the loop detection's special-tag bit 21 match that list in
 * stock2's own use.
 *
 * THE OBSERVER'S PRECONDITION (TASKS #692 safety, W1112): a profile bit sends a matched frame where that exception's row of the
 * redirection table (GPE table 0x49) says — DATA (W1110, 7.5.1 mod_onu): data[0] bits 7:0 the queue, bit 8 snooping_enable;
 * gpe_redirection_table_init sets every row to queue 0xff, snooping 0, and no driver path sets snooping; only queues 176..183
 * (CPU egress port 0x46, slot 2) reach the "exc" netdev; queue 255 is linked to no egress port. INFERENCE (W1110 §1-2: the
 * firmware's action is not in the driver): snooping 0 takes the frame out of forwarding, so on such a row the router's request
 * or the OLT side's answer would be LOST. (REFERENCE only, consistent with it: a third-party Falcon manual, external_repos/
 * difan_falcon_reference/ 08_data_flow/05_cpu_tap_and_mgmt_path §3.2-§3.4 — the mask selects, the row's queue + snooping_enable
 * decide redirect vs mirror; the exception netdev on CPU egress port 70 = 0x46.) Bench (W1108 §3, r676): rows 13 / 20 / 26 at queue 255, snooping 0; the "exc" netdev
 * received 0 frames; the router's port is bound to profile 1. So before any bit goes on, omcid READS (omcid_untag.c obs_ready):
 * each of the three rows (FIO_GPE_EXCEPTION_QUEUE_CFG_GET) must COPY (snooping 1) to a queue in 176..183; the router's LAN port's
 * profile (FIO_GPE_LAN_EXCEPTION_CFG_GET, lport 0) is where the LAN bits go; every GEM port's downstream profile
 * (FIO_GPE_ANI_EXCEPTION_CFG_GET) must be 5. Anything else, or a read refused: the observer is UNAVAILABLE — no bit is set and
 * a check ends UNAVAILABLE (never no_request / unanswered: those claim an observation), with the reason code
 * observer_unavailable. omcid configures no row itself:
 * making the observer work is TASKS #692's next step (a bench proof with real frames).
 *
 * ONE USE — THE CHECK (the service-level verdict of a router-side change: the owner's / the agent's uvlan, tvlan, mgmt_vlan).
 *  Armed (W1440 TI) at omcid's start and after every re-registration — the moments a line comes up again, an identity change
 *  among them — and on a router-side change after the start (omcid_svc.c: the document's armed_by says which), for
 *  OMCID_UT_CHECK_MS: ANSWERED as soon as the router's
 *  discovery is answered; at the end UNANSWERED when the router asked at least twice and got no answer, else NO_REQUEST (the
 *  router's session did not restart: nothing to judge). UNAVAILABLE at once when the precondition does not hold. The agent's
 *  revert timer reads it (ag_timer.c) — a router-side trial judged by the PLOAM state alone always read "held".
 *  (W1131, the user 2026-11-06: "We should deliver the traffic as the OLT requests unless we cannot do it physically because
 *  the hardware is not capable." The untagged VLAN's passive TRIAL that also lived here — W1090, Q14: the module choosing a
 *  service VLAN for the router's untagged frames — is gone with R9's automatic choice: omcid_place.h R9.)
 */
#ifndef OMCID_UNTAG_H
#define OMCID_UNTAG_H
#include "base/base.h"

struct omci_ctx;

#define OMCID_UT_EXC_PPPOE_BC  13u      /* the exception offsets (drv_onu_resource_gpe.h) */
#define OMCID_UT_EXC_DHCP      20u
#define OMCID_UT_EXC_PPPOE     26u
#define OMCID_UT_EXC_MASK      ((1u << OMCID_UT_EXC_PPPOE_BC) | (1u << OMCID_UT_EXC_DHCP) | (1u << OMCID_UT_EXC_PPPOE))
#define OMCID_UT_LAN_PORT      0u       /* the router's port: lport 0, the module's one Ethernet port */ /*@ W1108 §3 */
#define OMCID_UT_GEM_PROFILE   5u       /* every GEM port's (omcid_qos.h OMCID_EXC_PROFILE_GEM, omcid_api_gem.c binds it) */
#define OMCID_UT_EXC_QUEUE_LO  176u     /* the queues the "exc" netdev reads: CPU egress port 0x46's */ /*@ W1110 §2, §4 */
#define OMCID_UT_EXC_QUEUE_HI  183u

#define OMCID_UT_CHECK_MS   180000u     /* the check's window after it is armed */

enum { OMCID_UT_K_NONE, OMCID_UT_K_REQUEST, OMCID_UT_K_ANSWER };
enum { OMCID_UT_P_NONE, OMCID_UT_P_DHCP, OMCID_UT_P_PPPOE };
/* one exception frame, classified */
struct omcid_ut_frame {
	bool up;                 /* entering from the router's port (the exception header's direction bits clear) */
	s32  vid;                /* the outer tag's VID as the exception saw it; -1 untagged */
	u8   kind, proto, msg;   /* msg: the DHCP message type / the PPPoE discovery code */
	u8   src[6], dst[6];
	u8   client[6];          /* DHCP: the client hardware address (an OFFER may be broadcast); PPPoE: = dst / src */
};
/* frame = the exception header + the Ethernet frame (as the "exc" socket delivers it): 0 = a request or an answer (*f), < 0 =
 * neither (another exception, a frame cut short, another DHCP / PPPoE message) */
int omcid_ut_parse(const u8 *frame, u32 len, struct omcid_ut_frame *f);
/* is this exception frame one of the observer's (its index DHCP / PPPoE discovery)? The socket layer hands it back unchanged */
bool omcid_ut_index(const u8 *frame, u32 len);
/* one frame seen (the socket layer, on every frame omcid_ut_index takes) */
void omcid_ut_observe(const struct omcid_ut_frame *f, u32 now_ms);

/* arm the check (omcid_svc.c: the start, a re-registration, a router-side setting changed) */
void omcid_ut_check_arm(u32 now_ms);
/* every main-loop pass (omcid_svc_tick): the timers; the exception bits set / cleared on ctx as the watch needs them.
 * Bit 1 = the published state changed (write the document) */
u32  omcid_ut_tick(struct omci_ctx *ctx, u32 now_ms);
/* the exception bits as omcid_ut_tick last left them (true = set) */
bool omcid_ut_exc_on(void);
/* forget everything (the start, a MIB rebuilt keeps the check) */
void omcid_ut_reset(void);
/* the daemon's exit: the exception bits cleared when they are set (no one reads the copies). 0 = done or nothing to do. A crash
 * leaves them set: they went on only over rows that COPY (the precondition above), so the frames are still forwarded and only
 * the copies wait on the exc queue — INFERENCE */ /*@ W1110 §1 */
int  omcid_ut_stop(struct omci_ctx *ctx);

/*@ the published state (the Service Map's service_check member, STATUS_SCHEMA.md §39) */
/* UNAVAILABLE: the observer's precondition does not hold (above) — nothing was watched */
enum { OMCID_UT_C_OFF, OMCID_UT_C_WATCHING, OMCID_UT_C_ANSWERED, OMCID_UT_C_UNANSWERED, OMCID_UT_C_NO_REQUEST,
       OMCID_UT_C_UNAVAILABLE };
/* the reason code of a check that could not watch (published as `reason`; none = null) */
enum { OMCID_UT_REASON_NONE, OMCID_UT_REASON_OBSERVER };
struct omcid_ut_state {
	u8   check;                          /* OMCID_UT_C_* */
	u8   check_reason;                   /* OMCID_UT_REASON_*: the check could not watch */
	u8   check_proto;
	s32  check_vid;                      /* the VLAN the last answer came on (-1 untagged, -2 none) */
	u32  check_requests, check_answers;
	u32  check_since_ms;
};
const struct omcid_ut_state *omcid_ut_state(void);

#endif
