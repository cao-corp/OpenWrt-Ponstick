/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ug.h — `omng us_grant`: the upstream the OLT GRANTS this ONU, measured from OCTRLG's free-running counters (TASKS #593,
 * port_scoping/a4_specs/W769_593_bwmap_upstream_grant.md; document: port_scoping/omci_utils/STATUS_SCHEMA.md §21).
 *
 * PURE tier (host + MIPS): parsing the three driver views and turning counter samples into rates. The program (us_grant.c)
 * only reads files and the clock.
 *
 * Why counters and not the BW-map trace (W769 §2): arming the trace writes the GTC upstream block of the household's ONU,
 * may stop its upstream bursts, and an armed trace parks the PLOAM state machine in O0 on any reset (7.5.1 @0x698cc). The
 * counters are exact and need no write:
 *   txtcnt   (OCTRLG 0x9810)  every byte sent inside this ONU's allocations, idle fill included  => granted bytes
 *   txtbcntl (0x9804)         data bytes (low word of the 64-bit pair)                           => payload bytes
 *   txticnt  (0x980c)         idle GEM frames, UG_IDLE_FRAME_BYTES each (7.5.1 idle_len, W688)  => idle bytes
 *   txttcnt  (0x9814)         allocations served (= GTC ALL_TC on fibre, W769 §3.1)
 * All 32-bit and free-running: deltas are taken modulo 2^32 between samples UG_INTERVAL_MS apart (txtcnt wraps in 27.6 s at
 * the full line rate).
 * ⚠ OCTRLG counts only the allocations the module SERVED. A grant the GTC framer refused (W1437 part SO: an OLT whose dynamic
 * grants start at SStart 0 while the module's start offset is 0 — BWMSTAT TCOVLP+PLOGAP) never reaches OCTRLG, so a plateau
 * there is what the module accepted, not what the OLT granted. The driver counts the refused ones (GTC_REJ_TC, as the 1 s
 * sweep accumulates it): /proc/driver/onu/gtc_alarm `allocations_lost`, read at both ends of the window (lost_allocs). Any
 * refused during an O5 window with load => load "refused" (cap_kbps null: no OLT cap was measured). DATA for the threshold 0:
 * the household Huawei line reads 0 refused in service (DEVIATIONS B50's live read), a tester's line climbs every second.
 */
#ifndef UG_H
#define UG_H

#include "base/base.h"
#include "str/str.h"
#include <fcntl.h>

#define UG_VERSION            "1"
#define UG_LINE_BYTES_PS      155520000u   /* GPON upstream 1.24416 Gbit/s in bytes per second */
#define UG_LINE_KBPS          1244160u
#define UG_FRAMES_PS          8000u        /* one 125 us frame */
#define UG_IDLE_FRAME_BYTES   5u           /*@ an idle GEM frame = a bare GEM header (7.5.1 octrlg_idle_len_get, W688 §1.5) */
#define UG_INTERVAL_MS        200u
#define UG_WINDOW_DEF_MS      10000u       /*@ a speed test's upload phase lasts ~15 s (live MEO capture, W769 §3.6) */
#define UG_WINDOW_MIN_MS      3000u        /* shorter cannot hold UG_PLATEAU_MIN_BUCKETS one-second buckets */
#define UG_WINDOW_MAX_MS      20000u
#define UG_STALL_US           20000000u    /* an interval longer than this may hide a second txtcnt wrap: never summed */
#define UG_FULL_IDLE_PM       50u          /* the STRICT tier: an interval is FULL when idle fill <= 5 % of the grant */
/*@ THE CAP = A PLATEAU (W769 §4.2, thresholds from the live MEO capture + the W638/W688 fixtures):
 * the valid intervals are merged into buckets of >= 1 s; a bucket is LOADED when data >= 85 % of its grant; the cap is the
 * longest run of >= 3 consecutive loaded buckets (no dropped interval inside) whose grant rates stay within 5 % of the run's
 * highest. Live MEO speed test (DATA): 15 buckets at 495.0-508.0 Mbit/s (spread 25.6 per mille), data 888-985 per mille, idle
 * fill ~10 % — the ≤5 % FULL rule took 3 of them; the idle baseline's buckets carried 554-786 per mille data. */
#define UG_BUCKET_US          1000000u
#define UG_LOADED_DATA_PM     850u
#define UG_PLATEAU_SPREAD_PM  50u
#define UG_PLATEAU_MIN_BUCKETS 3u
#define UG_MAX_BUCKETS        32u          /* UG_WINDOW_MAX_MS / UG_BUCKET_US = 20, with room */
#define UG_MAX_IDS            24u          /* tcont_grant prints at most 24 Alloc-IDs (patch 99z8 GTC_TCG_IDS) */
#define UG_NO_SLOT            32u          /* tcont_grant's "not in GTC_TCONT" */

/* one sample of /proc/driver/onu/octrlg */
struct ug_ctr {
	u32 ctrl, txtpcnt, txttcnt, txticnt, txtcnt, txtbcntl;
};
/* 0 parsed · UG_PARSE_INACTIVE "octrlg not activated" · UG_PARSE_MISSING a field absent / not hex */
enum { UG_PARSE_OK = 0, UG_PARSE_INACTIVE = 1, UG_PARSE_MISSING = 2 };
int ug_parse_octrlg(const char *text, struct ug_ctr *c);

/* one bucket: consecutive valid intervals summing to >= UG_BUCKET_US */
struct ug_bucket {
	u64 grant, data, idle, dt_us, start_us;           /* start_us: offset from the window's first sample */
	bool gap_before;                                  /* a dropped interval separates it from the previous bucket */
};
/* the window's accumulator */
struct ug_acc {
	u32 valid, full, stalled, implausible, octrlg_off;
	u64 grant, payload, idle, allocs, dt_us;          /* sums over the VALID intervals */
	u32 min_kbps, max_kbps;                           /* spread of the valid intervals' grant rate */
	u64 seen_us;                                      /* every interval's duration, dropped ones included */
	u32 n_buckets;
	struct ug_bucket b[UG_MAX_BUCKETS];
	struct ug_bucket open;                            /* the bucket being filled (< UG_BUCKET_US: never judged) */
	bool gap;                                         /* a dropped interval since the last closed bucket */
};
/* the plateau (the cap): first bucket, count, the run's sums and its grant spread */
struct ug_plateau {
	u32 first, count;
	u64 grant, data, idle, dt_us;
	u32 min_kbps, max_kbps;
};
/* true and *p filled when the window holds a plateau of >= UG_PLATEAU_MIN_BUCKETS loaded, stable buckets */
bool ug_plateau_find(const struct ug_acc *a, struct ug_plateau *p);
/* a bucket is LOADED: data >= UG_LOADED_DATA_PM of its grant */
bool ug_bucket_loaded(const struct ug_bucket *b);
void ug_acc_init(struct ug_acc *a);
/* add the interval prev -> cur that lasted dt_us. Returns UG_IV_* */
enum { UG_IV_VALID = 0, UG_IV_STALLED = 1, UG_IV_IMPLAUSIBLE = 2, UG_IV_OFF = 3, UG_IV_EMPTY = 4 };
int ug_acc_add(struct ug_acc *a, const struct ug_ctr *prev, const struct ug_ctr *cur, u64 dt_us);
/* bytes over dt_us -> kbit/s, rounded */
u64 ug_kbps(u64 bytes, u64 dt_us);

/*@ /proc/driver/onu/tcont_grant (DEVIATIONS B41): one row per Alloc-ID */
struct ug_id {
	u32 alloc, slot, omcc, hits;
	u64 bytes;
};
/* 0 parsed (n rows, possibly 0) · -1 not the view's shape */
int ug_parse_tcont_grant(const char *text, struct ug_id *ids, u32 cap, u32 *n);
/*@ /proc/driver/onu/gtc_alarm's `allocations_lost=` line (the refused-allocation count of the current counter interval,
 * DEVIATIONS B64): 0 parsed · -1 absent (a driver without the line) or not a number */
int ug_parse_lost(const char *text, u64 *v);

/* what the program saw, besides the counters */
#define UG_E_NO_OCTRLG      0x0001u   /* /proc/driver/onu/octrlg unreadable */
#define UG_E_INACTIVE       0x0002u   /* "octrlg not activated" */
#define UG_E_PARSE          0x0004u   /* a field missing */
#define UG_E_OCTRLG_OFF     0x0008u   /* ctrl bit 0 clear: the counters read zero (7.5.1 octrlg_counter_get) */
#define UG_E_NO_STATUS      0x0010u   /* the PLOAM state was not readable */
#define UG_E_NOT_O5         0x0020u
#define UG_E_STALLED        0x0040u
#define UG_E_IMPLAUSIBLE    0x0080u
#define UG_E_INTERRUPTED    0x0100u
#define UG_E_NO_SPLIT       0x0200u   /* tcont_grant unreadable */
#define UG_E_SPLIT_PARSE    0x0400u
#define UG_E_LOST           0x0800u   /* octrlg became unreadable mid-window */
#define UG_E_TOO_SHORT      0x1000u   /* no valid interval */
#define UG_E_NO_LOST        0x2000u   /* the refused-allocation count was not readable at both ends, or went back (an interval
                                       * reset): refused and capped cannot be told apart */
struct ug_run {
	u32 window_ms;
	u64 elapsed_us;            /* first sample -> last sample */
	int state0, state1;        /* -1 unknown */
	u32 errors;
	bool lost_have;            /* lost_allocs is a reading */
	u64 lost_allocs;           /* allocations the module refused during the window */
	bool split_wanted;
	bool split_read;           /* tcont_grant read and parsed: alloc_ids[] comes from it */
	u32 n_ids;
	struct ug_id ids[UG_MAX_IDS];
	u64 cost_ms;
};
/* the load verdict of a window (a static string), or NULL when there is none to give */
const char *ug_load(const struct ug_acc *a, const struct ug_run *r);
/* the section's value: {"version":1,…} */ /*@ STATUS_SCHEMA §21 */
void ug_render(strbuf *sb, const struct ug_acc *a, const struct ug_run *r);

#endif
