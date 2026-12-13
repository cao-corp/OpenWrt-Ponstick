/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ngd_ev.h — omci_ngd's driver-event model: decode of the ONU and optic event FIFO elements, bounded rings, and the
 * /var/run/omci-ng/events.json body (task #452 step 2d, W486, 2026-09-25).
 *
 * PURE tier (no syscalls): compiles for the x86_64 host tests too. The device side (open, enable, read) is ngd_drv.c.
 * Evidence for every constant here: port_scoping/omci_utils/IMPL_STATUS_HUB.md §9 (driver source + oracle addresses).
 *
 * ⛔ CREDENTIALS (D12 as amended 2026-10-01, TASKS #521: LuCI shows everything; only what LEAVES the unit is masked): an
 *    upstream PLOAM Password (G.984.3 9.2.4.2, message id 2: password[10]) or Encryption_Key (9.2.4.5, id 5: key index,
 *    fragment index, key[8]) is KEPT and MARKED — the entry has secret = 1 and its credential bytes go to `cred` only,
 *    published as events.json's ploam[].credential {"secret": true, "kind", "hex", "text"} (schema class `secret`: every
 *    stripper removes it in every mode, every exporter masks it). Nothing else is stored as bytes: every other published
 *    PLOAM field is a decoded number or a fixed name (`info`, never a credential). ngd_ev_onu() still zeroes the FIFO
 *    element's payload before it returns (the caller wipes every element too): the only copy is the ring entry. Serial
 *    numbers and the PON-ID go to `ident` (class personal, D12). The daemon never LOGS a credential (no PLOAM line reaches
 *    syslog). ⛔ A DOWNSTREAM serial (Serial_Number_Mask, Assign_ONU-ID, Disable_Serial_Number are broadcast:
 *    every ONU on the PON receives its neighbours' serials) is kept only when it is THIS ONU's own, i.e. the one its
 *    last upstream Serial_Number_ONU carried; any other is dropped (`info` says target=other / target=unknown).
 * ⛔ OTHER PEOPLE'S DATA (TASKS #786, user 2026-11-16: "user data, either from the user or other people stays out of the logs
 *    and api too … anonymize the information in a way that is still useful for troubleshooting"): a message for another
 *    module (target=other, and target=unknown — before this ONU sent its own serial, which the OLT cannot have assigned) keeps
 *    its time, name and kind, and names that module by a PSEUDONYM, `neighbour=<A..Z, AA..DX>`, never by its ONU-ID or
 *    serial: an Assign_ONU-ID's decode loses its `assign=<ONU-ID>`; the entry keeps the module's 4-letter MAKER CODE (a
 *    maker code is diagnostic, DECISIONS D40: it identifies nobody). The pseudonym is
 *    the module's place in the order this boot first saw it (struct ngd_nb): the same module is the same letter in every
 *    document and report of the boot, so "the OLT assigned an ONU-ID to us and to neighbour A back to back" (W1097) still
 *    reads, and a restart of the daemon keeps the letters (omci_ngd.c keeps the table in a 0600 file under /var/run).
 */
#ifndef NGD_EV_H
#define NGD_EV_H

#include "base/base.h"
#include "str/str.h"
#include "omng_status.h"

/*@ ---- ONU event ids (drv_onu_event_interface.h; oracle event_add sites listed in IMPL_STATUS_HUB.md §9.2) ---- */
enum {
	NGD_ONU_EV_HARDWARE = 0, NGD_ONU_EV_PLOAM_DS = 1, NGD_ONU_EV_PLOAM_US = 2, NGD_ONU_EV_STATE = 3,
	NGD_ONU_EV_OMCI_RX = 4, NGD_ONU_EV_GTC_TCA = 5, NGD_ONU_EV_GPE_TCA = 6, NGD_ONU_EV_LAN_TCA = 7,
	NGD_ONU_EV_GTC_STATUS = 8, NGD_ONU_EV_SCE_BP = 9, NGD_ONU_EV_BWMAP = 10, NGD_ONU_EV_OMCI_TX = 11,
	NGD_ONU_EV_IOCTL_TRACE = 12, NGD_ONU_EV_LINK = 13, NGD_ONU_EV_15MIN = 14, NGD_ONU_EV_EXCEPTION = 15,
	NGD_ONU_EV_BRIDGE_TCA = 16, NGD_ONU_EV_BRIDGE_PORT_TCA = 17, NGD_ONU_EV_ALARM = 18, NGD_ONU_EV_TOD = 19,
	NGD_ONU_EV_LAN_PORT_INIT = 20, NGD_ONU_EV_LOOP = 21,
};
#define NGD_ONU_EV_IDS 22u

/*@ The mask omci_ngd enables on ITS OWN /dev/onu0 handle. Not subscribed: 0 (no producer in either driver), 4 and 11
 * (OMCI: the library counts it), 9 (SCE breakpoint, debug), 10 (BWMAP trace, per-frame), 12 (ioctl trace, debug; it
 * would also select a 16 KiB FIFO), 19 (ToD: one 56-byte NMEA element per second while ToD runs, no event value; and
 * bit 19 alone selects the SMALLEST FIFO, 128 B). Bit 15 (exception packet) has NO producer in either driver (only
 * the `onudea` debug CLI can raise it) and is set to select the 4 KiB FIFO in onu_event_enable_set's size ladder
 * (oracle @0x210e4-0x21114): 0x1000 bit 12 -> 16 KiB, bit 4 -> 8 KiB, bit 15 -> 4 KiB, else bit 19 ? 128 B : 512 B. */
#define NGD_ONU_EV_MASK ((1u << NGD_ONU_EV_PLOAM_DS) | (1u << NGD_ONU_EV_PLOAM_US) | (1u << NGD_ONU_EV_STATE) |      \
			 (1u << NGD_ONU_EV_GTC_TCA) | (1u << NGD_ONU_EV_GPE_TCA) | (1u << NGD_ONU_EV_LAN_TCA) |         \
			 (1u << NGD_ONU_EV_GTC_STATUS) | (1u << NGD_ONU_EV_LINK) | (1u << NGD_ONU_EV_15MIN) |          \
			 (1u << NGD_ONU_EV_EXCEPTION) | (1u << NGD_ONU_EV_BRIDGE_TCA) |                                 \
			 (1u << NGD_ONU_EV_BRIDGE_PORT_TCA) | (1u << NGD_ONU_EV_ALARM) |                               \
			 (1u << NGD_ONU_EV_LAN_PORT_INIT) | (1u << NGD_ONU_EV_LOOP))
/* The FIFO the driver allocates for a mask (onu_event_enable_set's ladder, both drivers). */
u32 ngd_onu_fifo_bytes(u32 mask);

/* ---- optic event ids (drv_optic_event_interface.h; the optic device has no mask: every event goes to every
 *      enabled handle, the servo tick (3) included) ---- */
enum {
	NGD_OPT_EV_EXIT = 0, NGD_OPT_EV_STATE = 1, NGD_OPT_EV_TABLE = 2, NGD_OPT_EV_SERVO = 3, NGD_OPT_EV_ALARM = 4,
	NGD_OPT_EV_TIMESTAMP = 5, NGD_OPT_EV_TX_DISABLE = 7, NGD_OPT_EV_TX_FAULT = 8,
};
/*@ ⚠ id 3 (the BOSA servo tick) NEVER reaches a user handle (W629 §A.1, DATA): 7.5.1's optic_thread_worker @0x1b58-0x1b90
 * runs the servo and consumes the element (`j 0x1d58` -> optic_fifo_read) before the per-handle clone loop; ours the same
 * (`continue`). Every fibre report shows servo_ticks 0. The decode is kept (a driver that cloned it would be counted);
 * servo_active is DERIVED from the getters' state instead (ngd_ev_seed_optic). */

/*@ ---- the optic getters omci_ngd reads ONCE per subscription (W629 §A.2; ids identical in the oracle and our tables;
 *      none clear-on-read: LIVE_SOURCES_498.md §1 goiesg IND, callag NONE, bosa_loopmode_get / optic_pin_cfg_get read
 *      ctrl words only) ---- */
#define NGD_FIO_GOI_EXT_STATUS_GET 0x405cc90fu   /* 92 B: [3] = the current optics FSM state, [0x1a] = mode */
#define NGD_FIO_CAL_LASER_AGE_GET  0x4004d005u   /*@ 4 B: ctrl+0x554, the laser age in s (the word event 5 carries) */
#define NGD_FIO_BOSA_LOOPMODE_GET  0x4004cf0bu   /* 4 B: config.bosa.loop_mode (0 none, 1 open, 2 dual, 3 combi) */
#define NGD_FIO_OPTIC_PIN_CFG_GET  0x4008dc04u   /* 8 B: u32 TX_DISABLE gpio, u32 TX_FAULT gpio (0xff = not wired) */
#define NGD_OPT_EXT_LEN 92u
#define NGD_OPT_MODE_BOSA 2u                     /*@ the only mode whose measure thread posts the servo tick (@0x500-0x508) */
#define NGD_OPT_STATE_RUN 9u
/* One seeding read: each getter's reply bytes (big-endian, as the driver wrote them) and whether it answered (rc 0). */
struct ngd_opt_seed {
	bool ext_ok, age_ok, loop_ok, pin_ok;
	u8 ext[NGD_OPT_EXT_LEN], age[4], loop[4], pin[8];
	s32 err;                  /* the first failure (-errno of the transport, or 1 = the driver's error code); 0 = none */
};
#define NGD_OPT_EV_IDS 9u
#define NGD_OPT_FIFO_BYTES 512u    /*@ optic_device_open: optic_fifo_init(..., 0x200) (oracle @0x1628) */

#ifdef NGD_SANDBOX
#define NGD_EV_LAZY_MS 12000u   /* tests only: the same rule on a scale the sandbox can wait for (> 2 x NGD_PUB_MIN_MS, so a
                                 * test can tell the two apart) */
#else
#define NGD_EV_LAZY_MS 60000u   /*@ a counters-only change waits at most this long for the file (W713 P3) */
#endif

/* ---- ring sizes (entries); the worst-case document is measured in ngd_ev_test (t_size) against NGD_EV_JSON_CAP ---- */
#define NGD_EV_TL_N 32u     /* PLOAM O-state timeline */
#define NGD_EV_PL_N 48u     /* PLOAM message log (a run of the same direction + type is ONE entry with a count) */
#define NGD_EV_PL_CHAT 4u   /* periodic chatter (Upstream_Overhead, Extended_Burst_Length, BER_Interval, REI) joins its entry among the newest 4 */
/*@ THE PLOAM EVIDENCE AROUND A STATE CHANGE (TASKS #538 b, W649). r605 on the household fibre: the O5->O6->O2 drop at 2175 s
 * left no PLOAM in the report — the re-activation burst pushed 47 entries through the 48-entry ring before the logger's
 * next slow tick read events.json (60 s), so the message that caused the drop was gone. An entry pushed out of the ring
 * (`ploam`) is therefore KEPT, in `ploam_kept`, when it lies within NGD_EV_PL_BEFORE entries before or NGD_EV_PL_AFTER
 * entries after any recorded state change (the timeline's event entries; their pl_seq = how many PLOAM entries the ring
 * had taken when the change arrived). The driver posts a downstream PLOAM to the FIFO BEFORE its state handler runs and
 * the state change after it (ours: drv_onu_ploam.c's ploam_fsm logs the message before its handler runs; onu_gtc_ds_handle
 * and ploam_ds_insert post the state once ploam_fsm has returned; W649 §b.1), so the message that caused a change is the
 * newest entry BEFORE it. Each
 * entry is stored at most once (it moves from one ring to the other only when it would be lost): nothing is copied while
 * it is still in `ploam`. The kept ring is bounded (NGD_EV_PLK_N, oldest out first, counted in lost.ploam_kept). */
#define NGD_EV_PL_BEFORE 8u
#define NGD_EV_PL_AFTER 8u
#define NGD_EV_PLK_N 32u
#define NGD_EV_AL_N 32u     /* ONU + optic alarms */
#define NGD_EV_LK_N 32u     /* link / LAN port / loop / TCA / 15-min / GTC status */
#define NGD_EV_OS_N 8u      /* optic FSM states */
/*@ THE GAPS (W1288, TASKS #702: completeness for the agent API's lost[]): the windows in which a device's events were NOT
 * reaching the rings while this daemon ran — none of them is counted by a ring's lost{} (an element never read is never
 * pushed). One entry per window, oldest out first (lost.gaps):
 *   overflow      the driver's overflow flag on a read (the 7.5.1 driver exposes a FLAG per read, error == 1, no count of the
 *                 elements it dropped): from the previous drain's read (the last moment the handle was known not overfull)
 *                 through the daemon's own pause (ovf_trip: mask 0) to the re-enable; open while the pause lasts, and for
 *                 the rest of the boot when the overflow cap gave the handle up
 *   stall         the guardian suspended the handles (the daemon did not read for NGD_EV_STALL_MS): suspended_at -> re-enable
 *   unsubscribed  a subscribed handle went down (read / enable failure, the device gone): dev_down -> the next subscription
 * A window is open (to_ms unset) until it ends; a device has at most one open window (a stall or a failure inside an open
 * one is part of it). The time before the FIRST subscription of a daemon is no gap (nothing was subscribed yet: since_ms). */
#define NGD_EV_GAP_N 8u
enum { NGD_GAP_OVERFLOW = 0, NGD_GAP_STALL = 1, NGD_GAP_UNSUBSCRIBED = 2 };
/*@ THE RX DIP (TASKS #878 item 2, W1460 part H2; borrowed from a third-party SFP firmware's logger: "received power 1.5 dB under
 * its running mean, at most once an hour"). An OBSERVATION: it changes nothing on the line, proposes no setting, and reads
 * nothing new — its input is the live sampler's SLOW ring (one sample a minute, 24 h: optic.rx_nw, the BOSA receive status the
 * sampler already reads, and pon.state), evaluated once per SLOW sample (ngd_ev_rx_dip). The rule:
 *   ELIGIBLE  a minute sample whose pon.state is 5 (O5) with a non-null rx_nw above 0, and that lies at least NGD_DIP_SETTLE_MS
 *             after the newest sample of the ring that was NOT so (out of O5, the light gone, a failed read).
 *             Why not outside O5: the light out of service is the dark of an outage or the ranging before it — not the level
 *             the line delivers; an outage's zeros would pull the mean down and hide the next real dip.
 *             Why the settle time: a SLOW sample is the MEAN of the minute's reads while a page watches (gauges), but its
 *             pon.state is the minute's LAST read (states) — the minute in which the line came back reads O5 with a light mean
 *             that is part dark: a false dip. NGD_DIP_SETTLE_MS = that minute plus two of margin.
 *   MEAN      the plain (linear, nW) mean of the eligible samples of the last NGD_DIP_WINDOW_MS before the newest one (the newest
 *             is the reading judged, not part of its own baseline); at least NGD_DIP_MIN_SAMPLES of them. The borrowed rule
 *             averages dBm over its whole ring including the newest; ours is linear because the daemon has no floating point —
 *             on a steady line the two agree to well under 0.1 dB.
 *   DIP       the newest sample is eligible and rx_nw x 10000 < mean x NGD_DIP_RATIO_X10000 (more than 1.5 dB under the mean),
 *             and no dip was recorded in the NGD_DIP_GAP_MS before it. A slow drift does not fire: the mean follows it (a
 *             linear drift is judged against its own midpoint, half the drift of the window).
 * The entry: the sample's time, the reading, the mean, how many samples the mean holds. The limit's clock is the ring itself
 * (the newest entry): a daemon restart starts both afresh. */
#define NGD_DIP_N 8u                   /* entries kept (the oldest out first, counted in lost.rx_dips) */
#define NGD_DIP_RATIO_X10000 7079u     /* 10^(-1.5/10) = 0.70795 truncated: below it is MORE than 1.5 dB under (the borrowed
                                          threshold, unchanged) */
#define NGD_DIP_MIN_SAMPLES 30u        /* half an hour of in-service minutes: fewer is a line just come up — a level, not a mean
                                          (the borrowed rule's own minimum) */
#define NGD_DIP_SETTLE_MS 180000u      /* see ELIGIBLE above */
#define NGD_DIP_WINDOW_MS 86400000u    /* 24 h: the whole SLOW ring (NGD_LIVE_SLOW_CAP x 60 s) — and no older sample a ring
                                          restored after a long pause may still hold */
#define NGD_DIP_GAP_MS 3600000u        /* at most one entry an hour: a lasting step down repeats hourly until the mean has
                                          followed it to within 1.5 dB (the borrowed rule's limit) */
struct ngd_ev_dip { u64 t_ms; u32 rx_nw, mean_nw, samples, pad_; };
struct ngd_live_ring;
struct ngd_ev_gap { u64 from_ms, to_ms; u8 dev, cause, open, pad_; };
/*@ THE NEIGHBOUR PSEUDONYMS (TASKS #786): one per serial that was not this ONU's own, in the order this boot first saw it —
 * "A".."Z", then "AA".."DX" (NGD_NB_N); a serial past the table is named NGD_NB_MORE. Only a KEYED digest of each serial is
 * held (tag: the first 8 bytes of HMAC-SHA256(key, serial)), never the serial: the key is random per boot (omci_ngd.c: the
 * kernel's CRNG), so the table cannot be turned back into serials once the boot is over, and only the letters are ever
 * published. POD: omci_ngd.c stores it whole in NGD_NB_PATH (0600, tmpfs: per boot) so that a restart keeps the letters. */
#define NGD_NB_N 128u
#define NGD_NB_MAGIC 0x4e47424eu         /* "NGBN" */
#define NGD_NB_VERSION 1u
#define NGD_NB_MORE "more"
struct ngd_nb {
	u32 magic, version, size, n;     /* n: neighbours named so far (<= NGD_NB_N) */
	u8 key[32];
	u64 tag[NGD_NB_N];
};
#define NGD_EV_JSON_CAP 57344u   /*@ the maximal document measures 45,688 B with every PLOAM entry a decode at its longest,
                                  * 54,728 B with every one a credential at its longest (TASKS #521 added the credential
                                  * object, #538 the 32-entry ploam_kept ring and the timeline's driver_ms / driver_mono_ms,
                                  * r626 the daemon object; ngd_ev_test t_size measures both, 2026-10-07). ⚠ pon_watch stores at most 64 KiB of a
                                  * document (OMNG_MAX_BYTES), after the stripper removed every credential */
#define NGD_EV_SERVO_ACTIVE_MS 5000u   /* a servo tick within this window counts as an active servo (see servo_active) */

#define NGD_EV_INFO 48u
#define NGD_EV_IDENT 8u
#define NGD_EV_CRED 10u            /* the longest credential: the PLOAM password (10 bytes); a key fragment is 8 */

enum { NGD_DIR_DS = 0, NGD_DIR_US = 1 };
enum { NGD_IDENT_NONE = 0, NGD_IDENT_SN = 1, NGD_IDENT_TEXT = 2 };
enum { NGD_CRED_NONE = 0, NGD_CRED_PASSWORD = 1, NGD_CRED_KEY = 2 };

/*@ elapsed = the driver's ploam_state_data_get.elapsed_msec: NOT an elapsed time but the driver's millisecond clock when the
 * state was set (7.5.1 ploam_fsm_state_set @0x69fb4-0x69fcc: IFXOS_ElapsedTimeMSecGet(0) -> ctx+8; drv_ifxos.ko @0x1a00:
 * (jiffies << 2) - ref, i.e. jiffies x 4 ms at HZ 250, mod 2^32). Published as driver_ms (and, v1's key kept, elapsed_ms) and
 * placed on the mono_ms axis as driver_mono_ms (ngd_ev_driver_mono). pl_seq = pl_n when the entry was pushed. */
struct ngd_ev_tl { u64 t_ms; u32 state, prev, elapsed; u8 initial, pad_[3]; u32 pl_seq; };
struct ngd_ev_pl {
	u64 t_ms, last_ms;
	u32 count;
	u8 dir, id, onu_id, secret, has_onu, ident_kind, ident_len, cred_kind;   /* secret: a credential entry (cred_kind) */
	u8 ident[NGD_EV_IDENT];
	char info[NGD_EV_INFO];
	u8 cred_len, cred[NGD_EV_CRED];                /* the credential bytes (class secret), only when secret */
	/*@ TASKS #701 (W1097): the MAKER CODE (G.984.3 vendor id, the serial's first 4 bytes) of a downstream serial-carrying
	 * message (Serial_Number_Mask, Assign_ONU-ID, Disable_Serial_Number) — kept for a neighbour's serial too, whose 8 bytes
	 * are dropped (and whose `info` names it by its pseudonym, TASKS #786). Not published in events.json; the drop record
	 * (ngd_drop.h) carries it, so "the OLT re-ranged several ONUs" can be told from "the OLT kicked only us". */
	u8 has_maker, maker[4];
};
enum { NGD_AL_ONU = 0, NGD_AL_OPTIC = 1 };
enum { NGD_ALK_ALARM = 0, NGD_ALK_TX_FAULT = 1, NGD_ALK_TX_DISABLE = 2 };
struct ngd_ev_al { u64 t_ms; u32 code; u8 source, kind, set, pad_; };
enum {
	NGD_LK_LINK = 0, NGD_LK_LAN_PORT_INIT, NGD_LK_LOOP, NGD_LK_GTC_TCA, NGD_LK_GPE_TCA, NGD_LK_LAN_TCA,
	NGD_LK_BRIDGE_TCA, NGD_LK_BRIDGE_PORT_TCA, NGD_LK_15MIN, NGD_LK_GTC_STATUS, NGD_LK_KINDS
};
#define NGD_LK_HAS_PORT 1u
#define NGD_LK_HAS_INDEX 2u
#define NGD_LK_HAS_OLDNEW 4u   /* old + new */
#define NGD_LK_HAS_NEW 8u      /* new only */
#define NGD_LK_HAS_SPEED 16u   /* speed + duplex */
struct ngd_ev_lk { u64 t_ms; u32 port, index, old, nw, speed, duplex; u8 kind, has, pad_[2]; };
struct ngd_ev_os { u64 t_ms; u32 state; };

/* the last GTC status (ONU_EVENT_GTC_STATUS_CHANGE, struct gtc_status: 11 u32, 44 B) */
struct ngd_ev_gtc { u64 t_ms; u32 w[11]; bool valid; };

struct ngd_ev_dev {           /* per device: subscription + counters */
	bool subscribed;
	s32 error;                /* last open/enable/read failure (-errno or the driver's code); has_error */
	bool has_error;
	u32 mask;                 /* ONU: the mask the driver reports for our handle */
	u64 since_ms;
	u32 events, malformed, unknown, overflows, overflow_reads;
	bool last_overflow;       /* the previous read carried the overflow flag */
	u32 by_id[NGD_ONU_EV_IDS];
};

/*@ r626 (W713 P2/P6): what the daemon itself spends — its wake-ups and its document renderings (events.json `daemon`). These
 * move at every wake-up, so they never make the document dirty by themselves: they are refreshed whenever events.json is
 * rendered for another reason, and at once on SIGUSR1. */
/*@ (TASKS #632 N2.3: rules.json is omcid's — its slot is gone) */
enum { NGD_DOC_NGD = 0, NGD_DOC_EVENTS = 1, NGD_DOC_N = 2 };
#define NGD_WAKE_SLOW_MS 500u          /* a wake-up this long is counted (wake_slow) and logged */
struct ngd_ev_daemon {
	u32 wakes;                         /* poll() returns that started a wake-up */
	u32 renders[NGD_DOC_N];            /* documents rendered (ngd.json, events.json) */
	u32 writes[NGD_DOC_N];             /* of them, written (the content differed) */
	/*@ r626 (W713 F6/P6c): how long the wake-ups take, and where the longest one went */
	u32 wake_last_ms, wake_max_ms, wake_slow;
	u64 wake_max_at_ms;                /* CLOCK_MONOTONIC ms the longest one began */
	const char *wake_max_phase;        /* its longest part (a static name; NULL before any wake-up) */
	u32 wake_max_phase_ms;
};

struct ngd_ev {
	struct ngd_ev_dev onu, opt;
	/* optic scalars */
	u32 servo_ticks;
	u64 servo_last_ms;
	bool servo_active;        /*@ as last published: flips are a change. True when the getters' state says the worker
	                           * runs a servo (state RUN, mode BOSA, loop mode 1..3: W629 §A.2) or a tick arrived
	                           * within NGD_EV_SERVO_ACTIVE_MS */
	bool has_opt_state, has_laser_age, has_tx_fault, has_tx_disable;
	u32 opt_state, laser_age_s, tx_fault, tx_disable;
	u64 opt_state_ms;
	bool opt_state_seeded;    /* the current state came from the seeding getter, not from an event */
	/* the seed (ngd_ev_seed_optic): once per optic subscription */
	bool has_opt_mode, has_loop_mode, has_pins, has_seed;
	u32 opt_mode, loop_mode, pin_tx_disable, pin_tx_fault;   /* pins: 0xff = not wired */
	u64 seed_ms;
	s32 seed_err;
	/* the stall guardian (omci_ngd.c): a child process sharing the handles that stops the drivers cloning into them
	 * when the daemon has not read for NGD_EV_STALL_MS (an overflow of OUR ONU handle prints the line stock's monitor
	 * reboots on) */
	bool guard_running;
	u32 guard_starts, suspends;
	u64 suspended_ms;
	u32 ovf_trips;            /* ONU overflow episodes this boot (the daemon's own trip, NGD_EV_OVF_MAX) */
	u8 own_sn[8];             /* this ONU's serial, from its last upstream Serial_Number_ONU */
	bool has_own_sn;
	struct ngd_nb nb;         /* the neighbours' pseudonyms (above); ngd_nb_init gives it its key */ /*@ TASKS #786 */
	bool ovf_blocked;         /* the ONU handle was given up for the rest of the boot */
	struct ngd_ev_gtc gtc;
	/* rings: next write index + total pushed (lost = pushed - N when larger) */
	struct ngd_ev_tl tl[NGD_EV_TL_N];
	struct ngd_ev_pl pl[NGD_EV_PL_N];
	struct ngd_ev_al al[NGD_EV_AL_N];
	struct ngd_ev_lk lk[NGD_EV_LK_N];
	struct ngd_ev_os os[NGD_EV_OS_N];
	struct ngd_ev_pl plk[NGD_EV_PLK_N];       /*@ PLOAM entries kept past the ring because a state change is near (#538 b) */
	u32 tl_n, pl_n, al_n, lk_n, os_n, plk_n;  /* pushed so far (the newest is [(n-1) % N]) */
	struct ngd_ev_gap gap[NGD_EV_GAP_N];      /* the windows a device's events were not read (above) */ /*@ W1288 */
	u32 gap_n;
	struct ngd_ev_dip dip[NGD_DIP_N];         /* the Rx dips (above) */ /*@ TASKS #878 */
	u32 dip_n;
	/*@ r626 (W713 F2/P3): what changed since the last render. dirty = MATERIAL — a new ring entry (timeline, a new PLOAM entry or
	 * a changed decode, ploam_kept, alarms, link, optic_states), a subscription / guardian / overflow / seed / servo / GTC change:
	 * published within NGD_PUB_MIN_MS as before. lazy = COUNTERS only — events, by_id, malformed, unknown, a PLOAM run's or
	 * chatter entry's count / last_ms (REI's error count included): published within NGD_EV_LAZY_MS, NGD_PUB_MIN_MS while a page
	 * watches (the live FAST tier), and at once on SIGUSR1 and SIGUSR2 (omci_ngd.c) */
	bool dirty;
	bool lazy;
	struct ngd_ev_daemon dmn;                 /* r626: the daemon's own work (never sets dirty) */
};

void ngd_ev_init(struct ngd_ev *m);
/* a fresh pseudonym table with this key (32 bytes: the boot's random key) — and the check a table read back from
 * NGD_NB_PATH must pass before it is used (magic, version, size, count within its cap) */ /*@ TASKS #786 */
void ngd_nb_init(struct ngd_nb *nb, const u8 key[32]);
bool ngd_nb_valid(const struct ngd_nb *nb);
/* the pseudonym of a serial that is not this ONU's own: its letter(s), the table grown when it is new (out: >= 5 bytes) */
void ngd_nb_name(struct ngd_nb *nb, const u8 sn[8], char out[8]);

/* One ONU FIFO element (onu_fifo_header {u32 id, u32 len} + payload, big-endian as the driver wrote it), exactly as
 * FIO_ONU_EVENT_FIFO returned it: len = the exchange length, overflow = the exchange's error == 1 (the driver's
 * per-handle overflow flag). The element is validated (header length == len - 8, the payload size the drivers emit
 * for that id); a failing one is counted (malformed / unknown) and recorded nowhere. el is WRITTEN: the payload bytes
 * of a credential-carrying PLOAM message are zeroed before this returns. Returns true when the model changed. */
bool ngd_ev_onu(struct ngd_ev *m, u64 now_ms, u8 *el, u32 len, bool overflow);

/* One optic FIFO element (optic_fifo_header {u32 id, u32 len} + payload). Returns true when the model changed
 * (a servo tick only counts: it changes nothing the document must be rewritten for). */
bool ngd_ev_optic(struct ngd_ev *m, u64 now_ms, const u8 *el, u32 len);

/* a device's gap (dev = NGD_DEV_ONU 0 / NGD_DEV_OPTIC 1, cause NGD_GAP_*). open: starts one at from_ms unless the device
 * has one open (then nothing); close: ends the device's open one at to_ms (none open: nothing); add: a window already over,
 * [from_ms, to_ms], unless the device has one open (it is inside it). Each sets dirty when it records something. */ /*@ W1288 */
void ngd_ev_gap_open(struct ngd_ev *m, u32 dev, u32 cause, u64 from_ms);
void ngd_ev_gap_close(struct ngd_ev *m, u32 dev, u64 to_ms);
void ngd_ev_gap_add(struct ngd_ev *m, u32 dev, u32 cause, u64 from_ms, u64 to_ms);

/* The PLOAM state read with FIO_PLOAM_STATE_GET right after subscribing: the timeline's first ("initial") entry. */
void ngd_ev_seed_state(struct ngd_ev *m, u64 now_ms, u32 curr, u32 prev, u32 elapsed_ms);

/* The optic getters' replies read right after an optic subscription (omci_ngd.c subscribe; again on every re-subscribe):
 * state (+ state_ms = now, state source "getter"), laser age, mode, loop mode, pin wiring; a getter that did not answer
 * leaves its field as it was. tx_fault / tx_disable_pin have NO getter and stay event-only. Re-evaluates
 * servo_active; sets dirty. */ /*@ W629 §A.2 */
void ngd_ev_seed_optic(struct ngd_ev *m, u64 now_ms, const struct ngd_opt_seed *s);

/* the Rx-dip rule (above) over the SLOW ring R right after its newest sample was pushed — c_rx / c_state: the
 * ring's columns of optic.rx_nw and pon.state (>= R->ncol: absent, nothing is judged). Returns true (dirty set) when it
 * recorded a dip; the newest entry (m->dip[(m->dip_n - 1) % NGD_DIP_N]) is that dip. */ /*@ TASKS #878 */
bool ngd_ev_rx_dip(struct ngd_ev *m, const struct ngd_live_ring *R, u32 c_rx, u32 c_state);

/* Re-evaluate servo_active at time now; returns true (and sets dirty) when it flipped. */
bool ngd_ev_tick(struct ngd_ev *m, u64 now_ms);

/*@ The driver's PLOAM-state clock (struct ngd_ev_tl.elapsed) on the CLOCK_MONOTONIC millisecond axis, given the mono time
 * the daemon read it at (TASKS #538 c, W649 §c). The driver's clock is jiffies x (1000/HZ) mod 2^32, and Linux starts jiffies
 * at INITIAL_JIFFIES = -300 s, so driver_ms + NGD_DRV_MS_SKEW == mono_ms (mod 2^32) up to the tick (r605 on fibre: every
 * entry within 25 ms, DATA). The stamp is older than the read: the read time minus the 32-bit distance back to it.
 * A stamp up to NGD_DRV_MS_SLACK AFTER the read (the two clocks tick apart) is clamped to the read time. Returns false
 * (null in the document) when the stamp is further after the read (the clocks disagree: not this kernel's relation), before
 * boot (the distance exceeds read_ms), or 2^31 ms (24.8 days) or more before the read (ambiguous mod 2^32). */
#define NGD_DRV_MS_SKEW 300000u
#define NGD_DRV_MS_SLACK 1000u
bool ngd_ev_driver_mono(u32 driver_ms, u64 read_ms, u64 *out);

/* Names (static strings; "unknown" for an id outside the tables). */
const char *ngd_ploam_name(u32 dir, u32 id);
const char *ngd_optic_state_name(u32 st);
const char *ngd_alarm_name(u32 source, u32 kind, u32 code);
const char *ngd_link_kind_name(u32 kind);

/* The events.json BODY: the envelope head and the "ngd_events" section (omng_env_close adds the tail). */
#define NGD_EV_TOOL "ngd_events"
void ngd_ev_json_body(strbuf *sb, const struct ngd_ev *m, const char *version, s32 pid);

#endif
