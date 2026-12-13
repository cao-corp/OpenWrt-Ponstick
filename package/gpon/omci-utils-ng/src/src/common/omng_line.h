/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_line.h — the ONE way an omci-utils-ng program LEAVES the PON line on purpose (TASKS #672 (3), W970 §1.3).
 *
 * Every deliberate leave goes through omng_line_leave(): a re-registration (omcid's reload, which then switches the line back
 * on itself; omcid's start after a restart or a crash, omcid_sys_crash.c line_cycle), a reboot (omng_reboot.c, every reboot
 * of ours) and a sysupgrade. What it does is decided HERE, once:
 *
 *  · THE DYING_GASP (TASKS #688, W1092, W1107; decision: build plan P6, port_scoping/isp_compat/OMCI_ENGINE_DECISIONS_2026-11-03.md
 *    §2). A REBOOT or an UPGRADE of ours is ANNOUNCED, as the operator's own ONT announces a clean stop: the FGW6 (MEO / PTIN,
 *    Broadcom bcmgpon) sends a software Dying_Gasp then (W1061 §6.5 / §7: bcm_ploamDyingGaspHandler; `gponctl stop --gasp`),
 *    every Huawei ONT build read sends one from its kernel PLOAM module (W1081 / W1086: hw_ker_ploam_send_dyinggasp), and an OLT
 *    that receives it can release the ONU at once (G.984.3's upstream PLOAM Dying_Gasp, message id 3; HSGQ's OLT marks the
 *    ONU offline on it, port_scoping/isp_compat/OLT_HSGQ_2026-11-03/). Whether to send it is the PERSONA's
 *    (omcid_persona.h `dying_gasp`): ON with no persona and for every persona whose OEM stack sends one; OFF for
 *    `ma5671a_own`, whose firmware is 7.5.1's — W967 Q1/Q2 (DATA, mod_onu.ko): no software path of the driver builds a
 *    Dying_Gasp, and every leave path just stops upstream. The caller passes that decision: a program outside omcid reads the
 *    one omcid publishes in its identity document (persona.json, the row `dying_gasp` of `persona.cells[]`, its
 *    `in_force.value`: omng_line_dying_gasp_wanted below; no document, no whole document or no row = ON, the no-persona value).
 *    A RE-REGISTRATION NEVER SENDS ONE, whatever the caller passes (decided here, in omng_line_leave: a future caller cannot
 *    bring it back) — the line is back on about half a second later. DATA (port_scoping/ISSUE_MEO_NOKIA_REJOIN.md §4-§5, W1107:
 *    jpatriarca, MEO Nokia OLT, r674, 2026-11-04, six `ubus call omcid reregister`, three of them ~2 s after a hand Dying_Gasp,
 *    alternated): without it the ONU was back in O5 in 20.6 / 18.2 / 16.6 s and held, 3 of 3; with it 32.1 / 26.3 / ~147 s, and
 *    after one of them the OLT deactivated the ONU 1.9 s and again 1.0 s after O5 (~120 s in O2 each time) — on the one line the
 *    Dying_Gasp was built for. A leave as long as a reboot is UNMEASURED: there the persona's decision stands (the FGW6's own
 *    clean stop announces one, W1061). res->dg reads "off" for a re-registration.
 *    #CLONE-DELTA(Dying_Gasp on a deliberate leave): 7.5.1's userland sends none (DEVIATIONS.md §G).
 *    What is sent, in O5 only (a PLOAMu reaches the OLT only while ranged, W967 §1.3): ONE FIO_GTC_PLOAM_SEND {ONU-ID, 0x03,
 *    ten 0 bytes, repeat 3} — G.984.3's message (octet 1 the ONU-ID, octet 2 the message id, octets 3-12 unspecified).
 *    DATA (W1092, the oracle's linux chain: gtc_func_tbl row 13 = {0x800d030d, in 13 B} -> gtc_ploam_send @0x3e358): the 12
 *    message bytes are copied verbatim, byte 12 is ploam_msg_send's repeat; the ONU-ID is FIO_GTC_STATUS_GET word 7
 *    (gtc_ll_status_get @0x56da8: GTC register 0x06c). Then OMNG_LINE_DG_GRACE_MS for the OLT's next PLOAMu grants
 *    (gtc_tx_control's 1 ms gap and the O0 flush would otherwise drop it, W967 "What I would make ours copy" 2), then the line
 *    off. Never on a leave that is not ours: a fault or an OLT deactivation (LOS / LOF, Deactivate_ONU-ID, Disable_SN) takes
 *    the ONU out of O5 without any of these callers.
 *  · WITHOUT a Dying_Gasp = what 7.5.1 does (W967 Q2): a re-registration switches the line off (FIO_ONU_LINE_ENABLE_SET 0,
 *    read back with FIO_ONU_LINE_ENABLE_GET); a reboot / sysupgrade does NOTHING to the line — the SoC reset stops the light.
 *
 * The core is PURE (host + MIPS): the driver calls go through omng_line_ops, so omcid issues them on its own handle and
 * the tests on a fake. omng_line_leave_dev() is the MIPS glue that opens /dev/onu0 for a program without a handle.
 * Test: make test-line (src/common/line_test.c, the decision table, the document's reader + mutants). */
#ifndef OMNG_LINE_H
#define OMNG_LINE_H

#include "base/base.h"

/*@ 7.5.1 literal ioctl ids and sizes (W967 §1.3 / Q2; our port's drv_onu_gtc_interface.h struct gtc_status, onu_id @28) */
#define OMNG_LINE_FIO_LINE_ENABLE_SET 0x80040107u      /* u32 in */
#define OMNG_LINE_FIO_LINE_ENABLE_GET 0x40040108u      /* u32 out */
#define OMNG_LINE_FIO_PLOAM_STATE_GET 0x400c0604u      /* {curr, previous, elapsed_ms} */
#define OMNG_LINE_FIO_GTC_STATUS_GET  0x402c0304u      /* 44 B; onu_id = word 7 */
#define OMNG_LINE_FIO_GTC_PLOAM_SEND  0x800d030du      /* 13 B: msg[12] (byte 0 = ONU-ID, byte 1 = message id), repeat */
#define OMNG_LINE_GTC_STATUS_SIZE 44u
#define OMNG_LINE_ONU_ID_OFF 28u
#define OMNG_LINE_PLOAM_DYING_GASP 0x03u               /* G.984.3 upstream message id */
#define OMNG_LINE_DG_REPEAT 3u                         /*@ ISSUE_MEO_NOKIA_REJOIN.md §4: Dying_Gasp x3 */
#define OMNG_LINE_DG_GRACE_MS 1000u                    /* ~1 s before the line goes off (the same test) */
#define OMNG_LINE_DYING_GASP_NO_PERSONA true          /* no persona / no published decision: a reboot announces */ /*@ TASKS #688 */

enum omng_line_why { OMNG_LINE_REREGISTER = 0, OMNG_LINE_REBOOT = 1, OMNG_LINE_UPGRADE = 2 };

/* what became of one leave's Dying_Gasp (the status documents' word: omng_line_dg_word) */
enum omng_line_dg {
	OMNG_LINE_DG_OFF = 0,          /* "off": not wanted (a re-registration; a reboot under a persona whose OEM sends none) */
	OMNG_LINE_DG_SENT,             /* "sent": the driver took it */
	OMNG_LINE_DG_NOT_O5,           /* "not_in_o5": the ONU was not registered (it would never reach the OLT) */
	OMNG_LINE_DG_NO_ONU_ID,        /* "no_onu_id": O5, but no ONU-ID (254 / 255) */
	OMNG_LINE_DG_NO_STATE,         /* "state_unreadable": the PLOAM state or the GTC status could not be read */
	OMNG_LINE_DG_SEND_FAILED,      /* "send_failed": the driver refused the send */
};

struct omng_line_ops {
	/* one typed driver call: the driver's errorcode (0 = OK) or a negative errno. in/out through buf (len bytes). */
	int (*ioctl)(void *user, u32 req, void *buf, u32 len);
	void (*sleep_ms)(void *user, u32 ms);
	void *user;
};

struct omng_line_res {
	s8 o_state;            /* the PLOAM state read first (0-7), -1 unknown (read only when a Dying_Gasp is wanted) */
	s16 onu_id;            /* the ONU-ID the Dying_Gasp carried, -1 none sent */
	bool gasp_sent;        /* FIO_GTC_PLOAM_SEND answered 0 */
	u8 dg;                 /* enum omng_line_dg */
	bool line_asked;       /* the line was switched off by this call */
	bool line_off;         /* ... and reads back off */
	int rc;                /* 0 = what was asked was done; < 0 = a driver call failed (the last such) */
};

const char *omng_line_why_name(enum omng_line_why why);
const char *omng_line_dg_word(u8 dg);   /* "off" · "sent" · "not_in_o5" · "no_onu_id" · "state_unreadable" · "send_failed" */
const char *omng_line_dg_text(u8 dg);   /* the same in plain words for a log line ("" for "off": nothing to say) */

/* The leave. Returns res->rc. dying_gasp is the persona's decision; a re-registration ignores it (never announced). Never sleeps
 * unless a Dying_Gasp was sent. */
int omng_line_leave(const struct omng_line_ops *ops, enum omng_line_why why, bool dying_gasp, struct omng_line_res *res);

/*@ omcid's published decision in its identity document (persona.json, STATUS_SCHEMA §24.1; W1408: omng_status.h
 * OMNG_PERSONA_DOC): the row `dying_gasp` of `persona.cells[]`, its `in_force.value` — 1 on / 0 off; OMNG_LINE_DOC_NO_ROW when
 * the document has no such row (or the row no on / off), OMNG_LINE_DOC_BAD when it is not ONE whole JSON text or not omcid's
 * (W1334 part R1: the row is the decision's one carrier, §5.6). PURE. */
#define OMNG_LINE_DOC_NO_ROW (-1)
#define OMNG_LINE_DOC_BAD    (-2)
int omng_line_doc_dying_gasp(const char *doc, u32 len);

#if defined(__mips__)
/* the decision for a program outside omcid: the document at path (omng_status.h OMNG_PERSONA_DOC on the unit) read whole, in a
 * static buffer of the document's bound (OMNG_PERSONA_DOC_MAX: touched at a reboot alone); no decision (no file, unreadable,
 * larger than its bound, not whole, not omcid's, no row) = OMNG_LINE_DYING_GASP_NO_PERSONA, and *why (may be NULL) the reason in
 * plain words for the caller's one log line — NULL when the document decided */
bool omng_line_dying_gasp_wanted(const char *path, const char **why);

/* The same on a /dev/onu0 of its own (a reboot / sysupgrade: the caller holds no handle). With dying_gasp false and a reboot
 * or upgrade it opens nothing (nothing to do; res->dg "off"). who names the caller in the one syslog line written when it
 * acted. res (may be NULL) = the outcome, for the caller's own record (omng_reboot.c: the kernel log). */
int omng_line_leave_dev(const char *who, enum omng_line_why why, bool dying_gasp, struct omng_line_res *res);
#endif

#endif
