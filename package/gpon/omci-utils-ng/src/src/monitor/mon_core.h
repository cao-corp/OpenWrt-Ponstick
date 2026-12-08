/* SPDX-License-Identifier: GPL-2.0-only */
/* mon_core.h — the PURE half of the libc-free `monitor` (omci-utils-ng, W476, 2026-09-25).
 *
 * Everything here is deterministic logic with no syscall, so it is unit-tested on the host (ASan/UBSan) and again on
 * MIPS under qemu (src/monitor/mon_test.c). The SYS half (event loop, ioctls, files, spawns) is monitor.c.
 *
 * Contract source: the SHIPPED stock2 ELF /opt/lantiq/bin/monitor (md5 272e9bf3…), explained by Wake's monitor.c +
 * shell_str.c; spec port_scoping/omci_utils/SPEC_CONFIG_ONU_MONITOR.md (W467) §4; user decisions D1/D2 in
 * port_scoping/omci_utils/DECISIONS.md; implementation notes port_scoping/omci_utils/IMPL_MONITOR.md.
 * Time is in MONITOR SECONDS (u32): 1 s on the unit; the test build may shrink the second (IMPL_MONITOR §3).
 */
#ifndef MON_CORE_H
#define MON_CORE_H

#include "base/base.h"
#include "ucf/ucf.h"
#include <signal.h>
#include "ucf/ucf.h"

/* ------------------------------------------------------------------------------------------------- config */
#define MON_LOS_EVENTS 5              /* stock: `sigstatenum < 5` / `== 5` (monitor.c:124-127, ELF @0x4010e2 cmpi 5) */
#define MON_LOS_WINDOW_DEFAULT 600    /* D1: default 10 min */
#define MON_LOS_WINDOW_MIN 10
#define MON_LOS_WINDOW_MAX 86400
#define MON_LOS_CONFIRM_S 10          /* D1: signal must stay back this long; a new loss inside it cancels */
#define MON_FIFO_THRESHOLD 25         /* stock: count > 25 (ELF @0x400c66 slti 26) */
#define MON_COP_THRESHOLD (-4000)     /* stock: errorcode < -4000 (ELF @0x400cba slti -4000) */
#define MON_TX_BACKOFF_MAX 60         /* D2 rate limit: seconds between re-enable attempts while TX will not stay on */
#define MON_ENV_RECHECK_CHECKS 60     /* O5 checks between two env re-reads of reboottry (60 x 5 ticks) */

/* TASKS #465 (user decision Q7 2026-09-25, W518): what > MON_FIFO_THRESHOLD NEW "FIFO[device] overflow"
 * lines do. gpon.onu.fifo_overflow_action: restart (default, also for an absent option) = restart omcid, the event
 * subscriber that has no stall guard of its own (IMPL_MONITOR.md §12); reboot = stock; log = one line, nothing else. */
enum mon_fifo_action { MON_FIFO_RESTART, MON_FIFO_REBOOT, MON_FIFO_LOG };
#define MON_FIFO_RESTART_GAP_S 300    /* at most one omcid restart per 5 min; lines meanwhile wait for the next one */

/* ------------------------------------------------------------------------------ omcid stuck (TASKS #583, W740; W757)
 * The FIFO overflow lines come late: omcid's event FIFO must FILL first (126 OMCI messages; at the OLT's ~1 retry per
 * second after it gave up, minutes — the live unit, r635, 2026-10-08: omcid stopped at ~45 s of uptime, the first line
 * came at 170 s, the restart at 223 s; r637, 2026-10-09: 12:27:15 → 12:30:18). Two verdicts, both on omcid's OWN OMCI counts
 * (TASKS #632 step 3, W830: its status document /var/run/omci-ng/omcid.json, `omci` — counted where omcid's OMCI ioctls pass,
 * as lib_hook's stats page counted them until then; mon_stuck_doc below reads them), each seen as soon as the condition starts:
 *   A "takes no OMCI"   — the OLT's messages still reach the DRIVER (/proc/driver/onu/status "OMCI downstream", every
 *                         frame mod_onu handled) while omcid reads none of them (the page's downstream count stands);
 *   B "answers no OMCI" — omcid still READS the OLT's requests (the page's downstream AR count moves) but sends no
 *                         response (its upstream AK count stands): a deadlock that leaves omcid's reader thread running,
 *                         which neither A nor the FIFO overflow can ever see (the reader keeps the FIFO empty). W757.
 * An EPISODE belongs to one omcid INSTANCE (`inst`: the caller's number for "this omcid process + this page file";
 * 0 = no omcid process known). Both verdicts need:
 *   · the page MOVED at least once while this instance ran (its lib_hook counts into this page: a page that never
 *     moves proves nothing; another instance — a respawn, a restart, a new page file — starts over),
 *   · no OMCI software download running (the driver's accumulator consumes the download sections itself: they reach
 *     the driver count and never omcid) — a Start (action 19) with no End (21) since, for at most MON_STUCK_DL_S,
 *   · O5 (only the verdicts and the driver reads are gated: the page is followed in every state).
 * A: the page unchanged for MON_STUCK_S, and MON_STUCK_MSGS frames counted by the driver after a base read
 *    MON_STUCK_READ_S after the page stopped had ALREADY reached the driver MON_STUCK_AGE_S earlier.
 * B: no response for MON_STUCK_S, and MON_STUCK_MSGS requests omcid read after its last response were already read
 *    MON_STUCK_AGE_S earlier. (A failed send counts as a response: the driver refusing omcid's answer is not omcid deaf.)
 * The AGE rule: a healthy omcid takes a frame, and answers a request, in milliseconds to seconds, so a frame racing a read
 * never counts.
 * ⚠ W757 (the r637 live stall): leaving O5 PAUSES the episodes, it never ends them. Before W757 an O5 exit wiped the
 * episode, and a deaf omcid never moves the page again — so the OLT re-ranging the ONU once (it does, when OMCI stops
 * answering) switched the check off for good and the 3-minute FIFO path restarted omcid instead.
 * One verdict per episode and kind: the page moving again (A), a response (B), or another instance starts a new one. What a
 * verdict does is gpon.onu.fifo_overflow_action's (the same condition, seen earlier), with the same restart gap. */
#define MON_STUCK_S 20u
#define MON_STUCK_MSGS 5u
#define MON_STUCK_READ_S 5u
#define MON_STUCK_AGE_S 10u
#define MON_STUCK_DL_S 900u
struct mon_stuck_in {                 /* one read of omcid's counts (omcid.json `omci`; the stats page until TASKS #632 step 3) */
	u32 down;                     /* downstream messages omcid read (all four AR/AK classes) */
	u32 req;                      /* of which requests (AR set, AK clear) */
	u32 rsp;                      /* upstream responses omcid sent (AK set, AR clear) + failed sends */
	u32 dl_start, dl_end;         /* Start / End software download requests */
};
struct mon_stuck {
	bool armed;                   /* a page was seen: tracking */
	bool moved;                   /* the page's downstream count moved while this instance ran */
	bool base_ok;                 /* A: drv0 holds the driver count read after the page stood still */
	bool full;                    /* A: the driver count reached drv0 + MON_STUCK_MSGS at the read at full_at */
	bool fired;                   /* A: this episode got its verdict */
	bool rq_full;                 /* B: MON_STUCK_MSGS requests read since the last response, first seen at rq_full_at */
	bool fired_b;                 /* B: this episode got its verdict */
	u32 inst;                     /* the instance the episodes belong to (0 = no omcid known) */
	u32 pg, pg_since;             /* the page's downstream count, and since when it stands */
	u32 rs, rs_since, rq0;        /* B: the response count, since when it stands, the request count at that time */
	u32 dl_start, dl_start_at;    /* the page's Start software download count, and when it last changed */
	u32 drv0, drv_at, drv_n;      /* A: the base, when the driver was last read, the frames counted at the verdict */
	u32 full_at, rq_full_at, rq_n;/* rq_n: B's requests at its verdict */
};
enum mon_stk { MON_STK_NONE, MON_STK_READ, MON_STK_DEAF };
/* One step per monitor tick with the page (page_ok false: no page / invalid; p may then be NULL) and the omcid instance.
 * MON_STK_READ: read the driver's OMCI count now and hand it to mon_stuck_drv. MON_STK_DEAF: verdict B — act once
 * (s->rq_n requests, unanswered for now - s->rs_since s). */
enum mon_stk mon_stuck_page(struct mon_stuck *s, u32 now, bool o5, bool page_ok, u32 inst, const struct mon_stuck_in *p);
/* The driver's OMCI downstream count read at `now` (wrap-safe; a count that went BACK — the module reloaded — is a new
 * base). true = verdict A: act once (s->drv_n frames). */
bool mon_stuck_drv(struct mon_stuck *s, u32 now, u32 drv);
/* TASKS #632 step 3 (W830): omcid's status document (doc[0..len), STATUS_SCHEMA §24) -> its counts and its process. true when it
 * is OUR omcid's (`"tool":"omcid"`) and carries the `omci` object: *pid = the envelope's pid, in->down = omci.down, in->req =
 * omci.requests, in->rsp = omci.answers + omci.send_failed (a failed send is a response: the stats page's rule), the software
 * download counts. omcid rewrites the document within a second of a change (doc_tick), so a hung omcid leaves it standing. */
bool mon_stuck_doc(const char *doc, u32 len, struct mon_stuck_in *in, s32 *pid);
/* mod_onu's /proc/driver/onu/status text (NUL-terminated) -> "OMCI downstream = N" (onu_proc_status_get prints a u32 with a
 * signed %d: read back as u32). false: no such line */
bool mon_onu_status_omci_down(const char *text, u32 *v);

/* ------------------------------------------------------------------- the module's own repair's wake (W1462 AO, part A)
 * The Connection assistant's `omci_assist auto` (fixes.uc auto, CODES.md §9) decides — by ITS diagnosis, the one definition of
 * the deactivation loop — whether the module repairs a line itself; the monitor only WAKES it, never decides: it is the resident
 * process that sees the PLOAM state each second and may start a program (the page must not be needed). Two wakes:
 *   loop  the line LEFT O5 (O5 -> any other state) for at least MON_AW_EXITS times within MON_AW_WINDOW_S, at that exit — at most
 *         once per MON_AW_GAP_S (a line flapping every 5 s: one ucode run per 2 minutes, while the evidence matures);
 *   hold  once per O5 session that has held MON_AW_HOLD_S (the expiries of a remembered choice: the OLT's maker or the identity
 *         changed, the module's own value was undone by the owner) — also under the gap.
 * A state that cannot be read (-1) changes nothing. Times in monitor seconds. */
#define MON_AW_EXITS 3u
#define MON_AW_WINDOW_S 600u
#define MON_AW_GAP_S 120u
#define MON_AW_HOLD_S 60u
struct mon_aw {
	int prev;                     /* the last state read (-1 = none yet) */
	u32 exit_at[MON_AW_EXITS];    /* the newest O5 exits, a ring */
	u32 nexit;                    /* exits recorded (saturating at MON_AW_EXITS) */
	u32 head;
	u32 o5_since;                 /* the current O5 session's start */
	bool held_woken;              /* this O5 session's hold wake is spent */
	bool woke;                    /* a wake was given (last_wake valid) */
	u32 last_wake;
};
enum { MON_AW_NONE = 0, MON_AW_LOOP = 1, MON_AW_HOLD = 2 };
/* one step per second with the PLOAM state (0-9, -1 unread) -> MON_AW_NONE / _LOOP / _HOLD (wake the assistant now) */
int mon_aw_step(struct mon_aw *w, u32 now, int state);

struct mon_cfg {
	/* stock options (gpon.onu.*), with stock's exact truth rules */
	bool vlandebug;               /* == "1" (shell_is_enabled) */
	bool lct_restart_try;         /* == "1" */
	s32 total_lct_wait;           /* atoi, "" -> 0 */
	s32 total_lct_try;
	char trackip1[64], trackip2[64];
	bool rebootlog;               /* == "1" */
	bool tryreboot;               /* == "1" */
	s32 totalrebootwait;          /* atoi */
	s32 totalreboottry;
	bool sigstatus;               /* disable_sigstatus != "1" (stock: EMPTY; '0' disabled it — TASKS #774) */
	bool txstatus;                /* enable_txstatus == "1" (stock: NON-EMPTY; '0' enabled it — TASKS #774) */
	/* NEW options (all default OFF / stock-on-hardware behaviour) */
	bool los_restore;             /* D1: gpon.onu.los_restore == "1" arms the 5-LOS restore gesture */
	u32 los_window_s;             /* D1: gpon.onu.los_restore_window seconds, default 600, clamped 10..86400 */
	bool cop_reboot;              /* gpon.onu.cop_reboot == "1": act on gpetr errorcode < -4000 (stock never does) */
	u8 fifo_action;               /* enum mon_fifo_action (gpon.onu.fifo_overflow_action) */
	bool fifo_action_bad;         /* the option holds something else: the default (restart) applies, logged once */
};
void mon_cfg_defaults(struct mon_cfg *c);
/* Fill from a loaded `gpon` package (section 'onu'); a missing section leaves the defaults. */
void mon_cfg_from_uci(struct mon_cfg *c, const ucf_pkg *p);
/* C atoi(): optional spaces, optional sign, leading digits; garbage -> 0; saturates instead of overflowing. */
s32 mon_atoi(const char *s);

/* ---------------------------------------------------------------------------- D1: the LOS restore gesture */
enum mon_los_state { MON_LOS_IDLE, MON_LOS_ARMED, MON_LOS_CONFIRM };
struct mon_los {
	u32 ev[MON_LOS_EVENTS];       /* ring of the most recent signal->LOS edge times */
	u32 n, head;
	enum mon_los_state st;
	u32 t_first;                  /* oldest edge of the armed series */
	u32 t_confirm;                /* when the signal came back while armed */
	u32 total;                    /* edges since start (status) */
	u32 t_last;                   /* F1: time of the previous step (a confirmation needs unbroken 1-s samples) */
	bool stepped;                 /* t_last is valid */
};
/* result bits of one step */
#define MON_LA_EDGE 0x01              /* a signal->LOS edge was counted */
#define MON_LA_ARMED 0x02             /* 5 edges inside the window, restore enabled: waiting for the signal */
#define MON_LA_CONFIRMING 0x04        /* armed and the signal is back: confirmation period started */
#define MON_LA_CANCEL 0x08            /* a loss during confirmation (or restore switched off) cancelled it */
#define MON_LA_EXPIRED 0x10           /* armed, but the signal did not return inside the window */
#define MON_LA_RESTORE 0x20           /* confirmed: the caller restores defaults now */
#define MON_LA_IGNORED 0x40           /* 5 edges inside the window but restore is disabled: logged, series reset */
#define MON_LA_UNKNOWN 0x80           /* F1: the CANCEL came from an unreadable sample or a sampling gap during confirmation */
#define MON_LOS_GAP_S 2               /* F1: during confirmation, two samples further apart than this = not observed = cancel */
void mon_los_init(struct mon_los *g);
/* One 1-second sample. prev/cur: loss_of_signal (0 = signal present, 1 = loss), -1 = unknown (driver error).
 * An unknown sample is NEVER "signal present": during the confirmation it cancels the gesture (F1, W490). */
u32 mon_los_step(struct mon_los *g, u32 now, int prev, int cur, bool enabled, u32 window_s, u32 confirm_s);
/* The LOS check is switched off (disable_sigstatus): an armed or confirming gesture is CANCELLED (MON_LA_CANCEL) and
 * the edge series is cleared, so nothing can fire when the check comes back (F1, W490). Returns 0 when idle. */
u32 mon_los_off(struct mon_los *g);
u32 mon_los_in_window(const struct mon_los *g, u32 now, u32 window_s);

/* --------------------------------------------------------------------------------- D2: the TX re-enable */
/* Which TX-off periods the monitor may undo (F6/F11, W492). An off period is classified ONCE, at its first off sample:
 *   DRIVER      TX was seen on, and at the first off sample the PLOAM state is O7 (the OLT's emergency stop) or the
 *               driver's power-save FSM is in a laser-off state (psm_state > MON_PSM_ACTIVE_MAX: ASLEEP, WATCH, ...).
 *               Not re-enabled while that cause lasts; re-enabled (with back-off) only if TX is still off after it ended.
 *   HOLD_START  TX has not been seen on since the monitor started (origin unknown, e.g. a disable made before a procd
 *               restart): never re-enabled.
 *   HOLD_DELIBERATE  TX was seen on and went off with the PLOAM and PSM states known and neither explains it: someone
 *               switched the laser off on purpose (`optic bosa_tx_disable`, a tool). Never re-enabled.
 *   HOLD_UNKNOWN     as DELIBERATE, but the PLOAM or PSM state was unreadable at the first off sample: never re-enabled.
 * A HOLD ends only when TX is seen on again (whoever switched it on). */
#define MON_TX_STABLE_S 60            /* F7: TX must stay on this long before the back-off is forgotten */
#define MON_PSM_ACTIVE_MAX 3          /* PSM states 0 IDLE, 1 ACTIVE, 2 ACTIVE_HELD, 3 ACTIVE_FREE: laser under normal control */
enum mon_txd { MON_TXD_UNKNOWN_TX, MON_TXD_ON, MON_TXD_HOLD, MON_TXD_UNKNOWN_STATE, MON_TXD_O7, MON_TXD_PSM, MON_TXD_BACKOFF,
	       MON_TXD_ENABLE };
enum mon_txc { MON_TXC_NONE, MON_TXC_DRIVER, MON_TXC_HOLD_START, MON_TXC_HOLD_DELIBERATE, MON_TXC_HOLD_UNKNOWN };
struct mon_tx {
	u32 next_try, backoff;
	u32 attempts;                 /* re-enables issued since start (status) */
	u32 on_since;                 /* start of the current TX-on run (F7) */
	bool seen_on, on_run;
	enum mon_txc cause;           /* classification of the current off period (NONE while TX is on) */
	enum mon_txd last;            /* the previous decision (the caller logs a change once) */
};
void mon_tx_init(struct mon_tx *t);
/* true when the power-save FSM state is one in which the driver may hold the laser off on purpose */
bool mon_psm_laser_off(int psm_state);
/* tx_enable / ploam_state / psm_state: -1 = unknown (the caller reads the two states only while TX is off).
 * MON_TXD_ENABLE means: issue FIO_BOSA_TX_ENABLE and log it. */
enum mon_txd mon_tx_decide(struct mon_tx *t, u32 now, int tx_enable, int ploam_state, int psm_state);

/* ------------------------------------------------------------------------------------------------ parsers */
/* copreboot's parse: the integer after the FIRST '=' up to the next space (atoi). false if there is no '='. */
bool mon_cli_errorcode(const char *reply, s32 *out);
/* The monitor's kernel-log counts, fed with raw bytes of /dev/kmsg records or of `dmesg` text (both line-based).
 * A line is counted once per pattern it contains. In kmsg mode (/dev/kmsg records) continuation lines (leading ' ')
 * are skipped and each matching record's sequence number goes to `ks` when set; `dmesg` text counts every line (N1). */
#define MON_KP_FIFO 0x01
#define MON_KP_FSM_O5 0x02
#define MON_KP_PLOAM_LOST 0x04
#define MON_KSEQ_CAP 1024             /* matching records remembered by the incremental reader (F10) */
struct mon_kseq {                     /* F10: matching records still in the kernel ring, in sequence order */
	u32 seq[MON_KSEQ_CAP];
	u8 pat[MON_KSEQ_CAP];
	u32 head, n;                  /* ring of n entries ending before head */
	u32 last;                     /* highest sequence number seen */
	bool have_last;
	bool overflow;                /* more than MON_KSEQ_CAP matching records, or one without a parsable sequence
					 number: the counts are no longer exact and the caller must count the whole ring */
};
struct mon_kcount {
	u32 fifo_overflow;            /* "FIFO[device] overflow"   (monitomcid onustatus) */
	u32 fsm_o5;                   /* "FSM O5"                  (vlanexec oltstatus1) */
	u32 ploam_lost;               /* "PLOAM Rx - message lost" (vlanexec oltstatus2) */
	u32 lines;
	char part[1024];              /* carry of an unterminated line between feeds (longer lines: tail dropped) */
	u32 plen;
	bool part_trunc;
	bool kmsg;                    /* input is /dev/kmsg records (set after mon_kcount_init) */
	struct mon_kseq *ks;          /* kmsg mode: where matching records' sequence numbers go (may be NULL) */
};
void mon_kcount_init(struct mon_kcount *k);
void mon_kcount_feed(struct mon_kcount *k, const char *buf, u32 n);
void mon_kcount_end(struct mon_kcount *k);
void mon_kseq_init(struct mon_kseq *s);
/* the sequence number of the /dev/kmsg record header "pri,seq,ts,flags;..." at s (n bytes); false if none */
bool mon_kmsg_seq(const char *s, u32 n, u32 *seq);
/* forget every record older than `oldest` (the first record a fresh /dev/kmsg reader gets): the ring rolled */
void mon_kseq_retire(struct mon_kseq *s, u32 oldest);
/* the whole-ring counts: how many remembered records carry each pattern */
void mon_kseq_counts(const struct mon_kseq *s, u32 *fifo, u32 *fsm_o5, u32 *ploam_lost);
/* the remembered records carrying `pat` whose sequence number is after `after` (wrap-safe) — the lines that are NEW
 * since an action; and the highest remembered sequence number carrying `pat` (false: none) */
u32 mon_kseq_count_after(const struct mon_kseq *s, u8 pat, u32 after);
bool mon_kseq_last(const struct mon_kseq *s, u8 pat, u32 *seq);
/* busybox ping's summary, as stock greps it (the INTENDED pattern: stock's ELF greps the literal "100%% packet
 * loss", which never matches — IMPL_MONITOR §2 L-2). */
bool mon_ping_all_lost(const char *out);
/* An IPv4 dotted quad (the only form the LuCI validator stores); refuses anything that could be an option. */
bool mon_ipv4_ok(const char *s);
/* Trim spaces, tabs, CR, LF at both ends in place (shell_trim). */
void mon_trim(char *s);

#endif
