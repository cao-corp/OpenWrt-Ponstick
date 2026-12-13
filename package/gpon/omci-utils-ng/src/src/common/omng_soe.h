/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_soe.h — THE UPSTREAM GRANT SCHEME'S STARTING POINT (W1447 part USO, TASKS #866 item 5). PURE tier.
 *
 * WHY. mod_onu's flag start_offset_enable (ctx+0x6EA) — 0: the OLT's grants counted from the burst's start, 1: the header offset
 * (an OLT that places grants at SStart 0) — is written in 7.5.1 only by the O5 Deactivate_ONU-ID handler and is 0 at every module
 * load (DATA: W1447 FH §5, the oracle sweep). Our driver's `auto` (DEVIATIONS B64) applies the handler's own decision in service
 * once grants are refused for 3 s. What it cannot save is the first seconds after each boot on an OLT whose scheme is not 0. The
 * owner (2026-12-03): remember what worked with this OLT, and know a maker's scheme — "if something changes, for instance the OLT
 * is replaced by another one … our gpon keeps using a wrong configuration": so a STARTING HINT, never a lock.
 *
 * THE RECORD (OMNG_SOE_REC_PATH, one line, written whole: temp + rename, only on a change):
 *   "soe1 <maker 4 chars> <hint 0|1|-> <default 0|1|-|x> <unix time>"
 *   maker    the OLT maker (OLT-G attribute 1) the module served last — the record speaks only for that maker
 *   hint     the flag the DRIVER's own evidence chose on that OLT (our auto's application, or a Deactivate's decision), - none
 *   default  the flag the family in force states for that maker (its `start_offset`), - none, x = refused on this line (rule iii)
 *
 * THE PRECEDENCE (omng_soe_choose — one function, one place; config_onu applies it at boot, omcid shows it): the owner's own
 * gpon.onu.start_offset when he set one > the hint, when its maker equals the kept OLT's > the maker's default > auto from 0.
 * gpon.onu.start_offset_learn = 0 turns the hint and the default off (the owner backs the whole thing out without a build). A
 * starting flag is applied with the EXISTING knob before ranging (start_offset_mode header / zero, then auto at once): nothing
 * pinned, the driver's detection runs as before.
 *
 * THE KEEPER (omng_soe_keep_step — omcid calls it each second with what gtc_alarm and the OLT-G say):
 *   learn    the flag changes while the driver decides (mode auto / off) and the OLT maker is known -> the hint follows it (ii);
 *   (i)      the OLT-G names another maker than the record's -> the hint is deleted (the record now speaks for the new maker);
 *   (iii)    the starting flag came from the hint or the default, and refused grants keep climbing in O5 for OMNG_SOE_DROP_MIN
 *            consecutive minutes with no change of the flag -> the hint is deleted (the default refused: x);
 *   nothing  otherwise — a record is written only when one of its fields changes. */
#ifndef OMNG_SOE_H
#define OMNG_SOE_H
#include "base/base.h"

#define OMNG_SOE_REC_PATH  "/etc/omci-ng/start_offset_hint"
#define OMNG_SOE_REC_MAX   64u
/*@ (iii): ten minutes. auto needs 3 s of evidence once grants are refused under load (B64); a correct starting flag refuses none
 * (DATA, W1447 FH §2: the line's v3 snapshots, 24 -> 24 over 180 s). Grants still refused in each of ten consecutive minutes with
 * no application means the driver cannot read the scheme (its sums stay below 2 — the idle refusals of the line's unpatched
 * reports) and the starting flag is the suspect; ten minutes rule out the transient refusals of a ranging or a burst, and stay
 * short against the hours a line runs */
#define OMNG_SOE_DROP_MIN  10u

enum { OMNG_SOE_SRC_AUTO = 0, OMNG_SOE_SRC_OWNER, OMNG_SOE_SRC_HINT, OMNG_SOE_SRC_MAKER, OMNG_SOE_SRC__N };
extern const char *const omng_soe_src_word[OMNG_SOE_SRC__N];   /* auto | owner | hint | maker_default */

struct omng_soe_rec {
	bool have;
	char maker[5];       /* 4 characters (a maker code), NUL-terminated */
	s8   hint;           /* -1 none, 0, 1 */
	s8   dflt;           /* -1 none, 0, 1, 2 = refused on this line */
	u32  when;           /* unix time of the last change */
};
bool omng_soe_rec_parse(const char *text, struct omng_soe_rec *r);
u32  omng_soe_rec_format(const struct omng_soe_rec *r, char *out, u32 cap);

struct omng_soe_choice {
	u8   src;            /* OMNG_SOE_SRC_* */
	s8   start;          /* the starting flag to apply before ranging (0 / 1); -1 = none (the driver's own 0) */
	char mode[8];        /*@ the mode to leave start_offset_mode in: the owner's word, else "auto" */
	char why[160];       /* plain words */
};
/* owner: gpon.onu.start_offset as stored ("" = not set; a word the caller already validated); learn: gpon.onu.start_offset_learn;
 * rec: the record (NULL / !have = none); kept: the kept OLT record's maker (NULL / "" = none held) */
void omng_soe_choose(const char *owner, bool learn, const struct omng_soe_rec *rec, const char *kept, struct omng_soe_choice *c);

/* one observation of the keeper (omcid: /proc/driver/onu/gtc_alarm and the OLT-G) */
struct omng_soe_obs {
	bool valid;          /* the driver's view was read */
	s8   flag;           /* start_offset_enable */
	char mode[8];        /* start_offset_mode */
	u64  lost;           /* allocations_lost (refused grants since load) */
	char olt[5];         /*@ the OLT-G maker this session ("" = not named yet) */
};
struct omng_soe_keep {
	bool init;           /* prev_flag holds a sample */
	s8   prev_flag;
	u8   boot_src;       /* the source that chose the starting flag (OMNG_SOE_SRC_*) */
	bool dropped;        /* (iii) acted (once per start) */
	u32  win_start;      /* (iii): the current minute's start (s) */
	u64  win_lost;       /* allocations_lost at its start */
	u8   climb;          /* consecutive minutes in which refused grants climbed */
};
void omng_soe_keep_init(struct omng_soe_keep *k, u8 boot_src);
/* one step: obs (now_s monotonic seconds), maker_dflt the family's flag for obs->olt (-1 none), wall the unix time for a record;
 * rec in / out -> true = the record changed (write it whole) */
bool omng_soe_keep_step(struct omng_soe_keep *k, const struct omng_soe_obs *obs, s8 maker_dflt, u32 now_s, u32 wall,
			struct omng_soe_rec *rec);
/* the fields of gtc_alarm the keeper reads (start_offset_enable=, start_offset_mode=, allocations_lost=) -> obs->valid */
void omng_soe_parse_alarm(const char *text, struct omng_soe_obs *obs);

/* the kept OLT record's maker (omcid_olt.h: "<8 + 28 hex> <event>", the first 4 bytes the OLT-G vendor id) -> false = none held */
#define OMNG_SOE_KEPT_PATH "/etc/omci-ng/olt_kept"
bool omng_soe_kept_maker(const char *line, char out[5]);

/* THE BOOT STEP (config_onu, before ranging): the starting flag through the EXISTING knob — start_offset_mode header (1) or zero
 * (0), which outside O5 only sets the flag at the driver's next 1 s tick; wait until gtc_alarm shows it (at most wait_ms, polled
 * every 100 ms), then `auto` at once, whatever happened: nothing is ever left pinned. -> 1 the flag took, 0 it did not show
 * within wait_ms (auto written all the same), -1 the knob refused a write (said in why) */
struct omng_soe_io {
	void *u;
	bool (*write)(void *u, const char *path, const char *v);
	bool (*read)(void *u, const char *path, char *out, u32 cap);
	void (*sleep_ms)(void *u, u32 ms);
};
int omng_soe_apply_start(const struct omng_soe_io *io, const char *param, const char *alarm, s8 start, u32 wait_ms, char *why,
			 u32 cap);

#endif
