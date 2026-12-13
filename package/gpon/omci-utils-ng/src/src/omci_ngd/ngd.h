/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ngd.h — omci_ngd, the companion daemon of OUR omcid (W478, 2026-09-25; TASKS #632 N2.3, N2.7), and — still in its PURE tier,
 * ngd_pure.c — some of OUR omcid's own pure code.
 *
 * omci_ngd (omci_ngd.c's head says the whole of it): a subscriber of omcid's ubus object since N2.7 (its own dynamic libubus
 * program) — omcid's events feed ngd.json (STATUS_SCHEMA §7; the compatibility engine they also fed is deleted, TASKS #672); the driver events
 * (events.json, the overflow guard), the live sampler and the shaper rescan are its own. Since N2.3 / N2.6 / W832 the rules, the
 * recipe triggers, the OMCI recording and the OMCI counters are omcid's: no cfg page, no event socket, no stats page.
 * OUR omcid's code that still lives in ngd_pure.c (TASKS #658 F3, port_scoping/a4_specs/W907_policy_rules_cleanup.md): the OMCI
 * counters' renderer and reader (ngd_omci_json, ngd_omci_parse, ngd_ring_read,
 * ngd_tally_*: omcid_sys_stats.c; its home is src/common, B's) and the gpon text readers of the Wake era (ngd_uci_*, ngd_env_*:
 * omci_ngd's cfg parse). TASKS #672 deleted the recipe executor, the policy stage and the compatibility engine; ngd_olt_override
 * (gpon.onu.olt_vendor, a retired option) went with them.
 * Notes, measurements and the difference table: port_scoping/omci_utils/IMPL_OMCI_NGD.md.
 *
 * This header is the PURE tier (no syscalls): it compiles for the x86_64 host tests too.
 */
#ifndef NGD_H
#define NGD_H

#include "omci_wire.h"
#include "omci_counters.h" /* struct omio_stats: omcid's counters, rendered by ngd_omci_json */
#include "omng_status.h"

#define NGD_VERSION "omci-utils-ng omci_ngd 1.3"

/* ---- paths (absolute in the drop-in build; the sandbox build prefixes "." after chdir to its root) ---- */
#define NGD_GPON_PATH  "/etc/config/gpon"
#define NGD_DIR        "/var/run/omci-ng"
#define NGD_STATE_PATH NGD_DIR "/state"
#define NGD_LOCK_PATH  NGD_DIR "/omci_ngd.lock"
#define NGD_JSON_PATH  NGD_DIR "/ngd.json"       /* the status document (STATUS_SCHEMA.md) */
#define NGD_EVENTS_PATH NGD_DIR "/events.json"   /*@ the driver-event document (step 2d, STATUS_SCHEMA.md §9) */
#define NGD_NB_PATH    NGD_DIR "/.neighbours"    /* the neighbours' pseudonym table of this boot (ngd_ev.h struct
                                                 * ngd_nb; 0600 — its key never leaves the unit, and no tool reads it) */ /*@ TASKS #786 */

/* ---- limits ---- */
#define NGD_CHECK_MS   2000u        /*@ Wake's reload gate: at most one stat per 2 s (ELF: slti (now-last),2) */
#define NGD_GPON_MAX   (128u * 1024u) /*@ bytes of /etc/config/gpon parsed; Wake parsed 4095 */
#define NGD_PUB_MIN_MS 5000u        /* ngd.json: at most one write per 5 s, and only when its content changed */
/* driver events (step 2d, ngd_ev.h / ngd_drv.h) */
#define NGD_EV_DRAIN_MAX 64u        /* FIFO elements handled per device per wake-up */
#define NGD_EV_OPTIC_MIN_MS 500u    /* the optic handle is polled at most this often: its FIFO (512 B) holds ~32 servo
                                     * ticks = ~1.7 s at the measured ~18 ticks/s, so 0.5 s leaves 1.2 s of margin */
/*@ The overflow guard (omci_ngd.c, W490 X1: an overflow of OUR ONU handle prints the line stock's monitor reboots on).
 * Rate x latency and the envelope: IMPL_STATUS_HUB.md §9.3.
 *  · the stall guardian, a child process sharing the handles: ONU data pending for NGD_EV_GRACE_MS with no ONU drain by
 *    the daemon since before the guardian saw it (the page's `drained`: a live daemon wakes and drains within milliseconds
 *    of a clone), or no heartbeat for NGD_EV_STALL_MS (it beats at every wake-up and wakes at least every NGD_CHECK_MS =
 *    2 s) -> it stops the drivers cloning into our handles (ONU mask 0 / optic disable) until the daemon is back and
 *    re-enables them;
 *  · an overflow episode the daemon itself sees (the driver's flag) -> ONU mask 0 at once, re-enabled after
 *    NGD_EV_OVF_COOLDOWN_MS; after NGD_EV_OVF_MAX episodes in one boot (counted in NGD_OVF_PATH, RAM) the ONU
 *    handle is given up until the next boot. */
#define NGD_EV_GRACE_MS 200u
#define NGD_EV_STALL_MS 3500u
#define NGD_EV_GUARD_MS 500u        /* the guardian's re-check while the handles are suspended */
#define NGD_EV_OVF_MAX 2u
#define NGD_OVF_PATH NGD_DIR "/ev_overflow"
#ifdef NGD_SANDBOX
#define NGD_EV_OVF_COOLDOWN_MS 3000u
#define NGD_EV_RETRY_MS 3000u       /* tests: the retry path must be reachable in seconds */
#else
#define NGD_EV_OVF_COOLDOWN_MS 60000u
#define NGD_EV_RETRY_MS 30000u      /* a device not there (or refusing) is retried this often, silently */
#endif
#define NGD_JSON_CAP   12288u       /*@ the largest body of ngd.json and of omcid's omci_stats.json, which shares this cap (ngd_test
                                       * prints both: "maximal ngd.json"): every counter at 2^32-1, a full error ring and a full
                                       * refusal tally (#592: NGD_TALLY_N items at their longest) in omci_stats.json; every OLT-G
                                       * byte escaped (W484) and the trace section (TASKS #486 P1) in ngd.json */

/*@ Wake's per-field byte limits (DATA: lib_hook.so get_uci_val a3 arguments, IMPL_OMCI_NGD.md E5). */
#define NGD_LIM_FLAG   16u

/*@ ---- config ----
 * W1023 (W1020: the readers of options TASKS #672 Part 2 retired): the gpon flags block — lib_hook's cfg page payload (struct
 * omio_cfg), which this daemon parsed /etc/config/gpon into for ngd.json's `cfg` section — is gone with its parse (ngd_cfg_parse,
 * ngd_cfg_identity_clear) and its differential against Wake's parse (test/parse_diff.py). Its two live words were
 * gpon.onu.iopmask and mock_mibs, both retired with the recipe executor and the rules (W970 §1.5); every other word was already
 * constant (the identity cleared, hook_debug unread); ngd.json's `cfg` section went with them (W1224).
 * The daemon still reads gpon.onu.omci_record (ngd_trace_enabled) from the same 2-s look. */

/* Find the FIRST "option KEY '" in content[0..len) (content ends at the first NUL, as strstr did), take the bytes
 * up to the next '\'', decode the two-byte escape "\0" into a NUL, and store at most `max` bytes into out.
 * Returns true if the key and a closing quote were found (out written), false otherwise (out untouched). */
bool ngd_uci_val(const char *content, size_t len, const char *key, u8 *out, size_t max);

/*@ gpon.onu.omci_record (the first "option omci_record '…'", as every flag here): 0 for "0", "no", "off", "false",
 * "disabled"; 1 for any other value and when the option is absent (recording is on by default, DESIGN §2.1). */
u32 ngd_trace_enabled(const char *buf, size_t len);

/* ---- helpers ---- */
/*@ 8 lowercase hex digits of olt[0..3], NUL-terminated (Wake: "%02x%02x%02x%02x"). */
void ngd_hex8(const u8 olt[4], char out[9]);

/*@ Decimal of v, no newline, NUL-terminated. Returns the length. (Wake: "%ld" of a 32-bit tv_sec.) */
u32 ngd_udec(u32 v, char out[11]);

/*@ ---- what this daemon knows of omcid (TASKS #632 N2.7: from the events of its ubus object `omcid`, ngd_ubus.h; N2.3-N2.6 from
 * omcid's documents and the stats page; before N2.3 from lib_hook's datagrams) ---- */
struct ngd_state {
	u32 last_pid;       /* omcid's pid (its omcid.json envelope, read once per new omcid object), 0 = never known */
	u32 instances;      /* omcid processes seen (a new envelope pid) */
	u32 resets;         /* MIB resets the OLT sent that omcid ran (mib.reset events by "olt") */
	u32 olts;           /* the OLT named itself (olt.identity from the OLT once its vendor id is known) */
	u32 last_reset_s;   /* CLOCK_MONOTONIC s of the newest one (the event's mono_ms) */
	u8 olt[4];          /* the OLT's vendor id */
	u32 have_olt;
	u8 olt_equip[OMIO_OLT_EQUIP_LEN];     /* its OLT-G equipment id (raw bytes) */
	u8 olt_version[OMIO_OLT_VERSION_LEN]; /* its OLT-G OLT version */
	u8 pad_[2];                           /* explicit: the struct is compared with memcmp */
	u32 have_equip, have_version;
};

/*@ omcid's status document /var/run/omci-ng/omcid.json as this daemon reads it — ONCE per new omcid object (TASKS #632 N2.7; the
 * envelope's "pid" and its `detect` section's "down_seen": the provider has talked to this omcid — the `config` trigger's gate) */
struct ngd_omcid_facts {
	u32 pid;            /* 0: none */
	bool down_seen;
};
/* Parse what this daemon needs out of omcid.json's text. false = not omcid's document (no "tool":"omcid" envelope, no pid) */
bool ngd_omcid_facts_parse(const char *doc, size_t len, struct ngd_omcid_facts *f);
/* A new omcid object's pid: NGD_OBS_INSTANCE when it is another process than the one the state names (instances counted) */
#define NGD_OBS_INSTANCE 0x01u
#define NGD_OBS_OLT      0x02u
u32 ngd_state_instance(struct ngd_state *s, u32 pid);
/* An olt.identity event from the OLT (origin olt): its stored attributes (have_* = the bytes were in the event), the Set's mask
 * (bits 15 / 14 / 13 = attributes 1 / 2 / 3 Set now) and known (the OLT named its vendor since omcid started). Each attribute the
 * mask names replaces the stored one, the vendor id also whenever known; NGD_OBS_OLT (olts counted) when known: every OLT-G Set
 * of the OLT once it has named itself (until N2.7: a new vendor id or a new Set time in omcid.json) */
u32 ngd_state_olt(struct ngd_state *s, bool known, u32 mask, const u8 *vendor, const u8 *equip, const u8 *version);

/*@ (TASKS #658 F3, W907: ngd_olt_decode — the replay's model of what omci_ngd did with lib_hook's OLT-G datagram — is gone: the
 *  replay and pol_xdiff decode the Set with OUR omcid's own pol_olt_note, src/omcid/pol/pol.h, whose tests took its cases) */

/* An OLT-G string attribute as printable ASCII: trailing NUL bytes dropped (padding); every byte outside 0x20..0x7e and
 * the backslash itself become "\xNN" (lowercase hex), so the text holds no control character and decodes unambiguously.
 * out needs 4 * n + 1 bytes. Returns the length. */
u32 ngd_attr_text(const u8 *b, u32 n, char *out);

/* ---- the error ring of OUR omcid's OMCI counters (omci_counters.h struct omio_err) ---- */
struct ngd_err {
	u32 dir, cls, inst, action, result, clock_s;
};
/*@ Copy the ring out of the counters, newest first: record n (head-1 down to head-16) is taken only if its slot's seq is
 * 2n+2 and its fields are in range (direction 0/1, action < 32, result 1..15); every other slot is skipped (another lap's,
 * never written). Read by the thread that counts (omcid's): no copy protocol (TASKS #658 F7). Returns the number of records
 * (0..OMIO_ERR_SLOTS). */
u32 ngd_ring_read(const struct omio_stats *live, struct ngd_err out[OMIO_ERR_SLOTS]);

/*@ ---- the refusal tally (TASKS #592, W768): every refused UPSTREAM answer of the current set-up, kept for the session ----
 * The error ring holds the last 16 answers only, and the OLT's routine polls (MEO: 4 refused PM Gets every 15 min) push the
 * set-up's refusals out of it — the assistant's verdict then changed with nothing on the line changing. The tally reads the
 * ring as it fills (every 2 s tick and every publication) and counts each answer once, per (class, instance, action, result):
 *   WRITES (Create 4 / Delete 6 / Set 8) belong to ONE set-up: a MIB reset (the page's mib_reset counter moved) forgets
 *   the ending cycle's writes and starts the new cycle; a write the ring already holds then counts only when it is
 *   stamped after the reset's 2 s clock step (the ring has no order against the reset, only the page clock — until TASKS
 *   #632 N2.3 the reset's own datagram also made that look within milliseconds; now the 2-s tick makes it);
 *   READS (every other action) are kept for the omcid instance (the tally lives in it: a new instance starts a new tally).
 * An answer of upstream direction with result 1..15 except 6 (busy) counts — the ones diagnose.uc calls refusals.
 * Full table: the read entry seen longest ago makes room; with only writes left the answer is counted in `dropped`.
 * `lost`: records the ring overwrote before they were read; `partial`: the tally began reading after omcid had answered (the
 * ring's older answers and the cycles before it are not in it) — both mean "a lower bound", and diagnose.uc then completes it
 * with the recording. ⛔ Classes, instances, actions, results and
 * counts only: never an attribute value (D12: diagnostic). */
#define NGD_TALLY_N 32u
struct ngd_tally_e {
	u16 cls, inst;
	u8 action, result;
	u16 pad;
	u32 n;                         /* answers counted */
	u32 first_s, last_s;           /* the page clock (clock_s) of the first and the newest */
};
struct ngd_tally {
	bool seen;                     /* the ring has been looked at once (the first look decides `partial`) */
	bool partial;
	u32 err_seen;                  /* the ring's records read so far (err_head) */
	u32 resets_seen;               /* the page's mib_reset counter at the start of the current cycle */
	u32 cycle_s;                   /* the page clock of the current cycle's MIB reset (0 = none seen) */
	u32 lost, dropped;
	u32 gen;                       /* moves at every change (the publisher's "nothing changed" key) */
	u32 n;
	struct ngd_tally_e e[NGD_TALLY_N];
};
void ngd_tally_init(struct ngd_tally *t);
/*@ (TASKS #658 F3, W907: ngd_tally_instance — omci_ngd's reset of the tally at a new omcid instance — is gone: since N2.7 the tally
 *  lives in omcid, omcid_sys_stats.c, and starts with each instance, ngd_tally_baseline) */
/*@ TASKS #632 N2.7 (W828): a tally that starts NOW, in the process that sends the answers (OUR omcid, omcid_sys_stats.c): what the
 * ring holds already is an earlier process's (not counted, not partial — this process sees every answer it sends from here) */
void ngd_tally_baseline(struct ngd_tally *t, const struct omio_stats *pg);
/* read the ring up to now: a MIB reset since the last look ends the cycle first (see above). page = the LIVE page */
void ngd_tally_sync(struct ngd_tally *t, const struct omio_stats *page);
/* omci_stats.json refused: the object, or null for t NULL */ /*@ STATUS_SCHEMA §27 */
void ngd_tally_json(strbuf *sb, const struct ngd_tally *t);
/*@ the `omci_stats` object (STATUS_SCHEMA §27): pg = a snapshot of omcid's counters (clock_s not published; never NULL), errs =
 * its ring newest first, tally #592's (NULL: refused null). OUR omcid's omci_stats.json (TASKS #632 N2.7, W828) */
void ngd_omci_json(strbuf *sb, const struct omio_stats *pg, const struct ngd_err *errs, u32 nerr, const struct ngd_tally *tally);
/*@ TASKS #632 W832: the inverse of ngd_omci_json for omcid's start — doc[0..len) a whole omci_stats.json; *out = the counters it
 * shows (the error ring rebuilt from last_errors, err_head = their number; created_s, attaches and the *_last_s as written;
 * a direction's AR + AK split as arak[2] / arak[1] — the renderer shows only those sums). 0 only when ngd_omci_json renders
 * *out back to the section's own bytes up to `"refused":` (scratch: scap >= NGD_JSON_CAP bytes for that rendering); -1 for
 * any other document (no section, not omcid's shape, an escape, a number over 2^32 - 1) */
int ngd_omci_parse(const char *doc, u32 len, struct omio_stats *out, char *scratch, u32 scap);


/*@ The stall guardian's view of the heartbeat (ngd_guard.c guard_loop): ms since beat (both u32 CLOCK_MONOTONIC ms, mod 2^32); a
 * beat AHEAD of now (written between the guardian's two reads) is age 0, never a wrapped ~2^32. (Inline since TASKS #658, W907:
 * the one function of ngd_pure.c the omng applet ngd_guard used — omng no longer links ngd_pure.c.) */
static inline u32 ngd_guard_age(u32 now, u32 beat)
{
	u32 age = now - beat;
	return (s32)age < 0 ? 0u : age;              /* ahead of the clock: written just now */
}

/*@ The stall guardian (W490 X1) as a program of its own (W892, TASKS #657 C4): the omng applet `ngd_guard` (ngd_guard.c), which
 * omci_ngd starts with posix_spawn (omci_ngd.c guard_start) instead of forking itself — a fork of this dynamic daemon carried
 * ~160-336 kB of copy-on-write pages (W885 §7.3). It inherits the event handles and THE GUARDIAN PAGE (a memfd — or, on a kernel
 * without memfd, an unlinked file in NGD_DIR — mapped MAP_SHARED by both) as numbered descriptors:
 *   NGD_GUARD_PROG ngd_guard --parent PID --page FD [--onu FD] [--optic FD]
 * The page: `magic` (written by the daemon before the first start: a guardian of another layout exits 3), the daemon's heartbeat
 * `beat_ms`, the guardian's `suspended` + `suspended_at`, `ready` (cleared by the daemon before each start, set by the
 * guardian once it holds only the handles and the page: an EXIT before it = "the guardian could not start"), and `drained`
 * (W1144, layout 2): the number of ONU drains the daemon has finished, stored after each drain's reads — the grace rule's
 * evidence that the daemon READ, where the heartbeat (stored before the drains) only says it woke. */
#define NGD_GUARD_PROG  "/usr/sbin/omng"
#define NGD_GUARD_MAGIC 0x4e47e002u          /*@ "NG", page layout 2 (W1144: `drained`) */
#define NGD_GUARD_PAGE  4096u                /* bytes mapped (the kernel rounds up to its page) */
#define NGD_GUARD_FD_MAX 1023u               /* the highest descriptor number ngd_guard accepts (and its close loop's end) */
struct ngd_guard { u32 magic, beat_ms, suspended, suspended_at, ready, drained, pad_[2]; };

/* Text form of the state ("key=value\n" lines) — the daemon's status file and its restart memory. */
u32 ngd_state_format(const struct ngd_state *s, char *buf, u32 cap);
/* Parse the text form back. Unknown keys and malformed lines are ignored; returns the number of keys taken. */
u32 ngd_state_parse(struct ngd_state *s, const char *buf, size_t len);

/*@ ---- omcid's events (TASKS #632 N2.7, W828: ngd_ubus.h parses them; this is what they do — PURE, so the host replay of a
 * recorded event stream runs the daemon's own decisions, test/ngd_replay.c) ----
 *   · UP (a new `omcid` object): NGD_OE_UP — the caller reads its pid from omcid.json (ngd_state_instance);
 *   · DOWN: NGD_OE_DOWN (a log line);
 *   · mib.reset by "olt": state.resets / last_reset_s: NGD_OE_RESET (the shaper rescan);
 *   · olt.identity from "olt": ngd_state_olt: NGD_OE_STATE;
 *   · session.state is not read (the PLOAM state is this daemon's own driver events').
 * (TASKS #672: omci.provisioned / omci.refused / omci.stall / recipe.run / policy.loaded fed the deleted engine only.)
 * now = CLOCK_MONOTONIC ms, now_s = the same in s (a mib.reset without mono_ms). Returns NGD_OE_* bits for the caller's side
 * effects. */
#include "ngd_ubus.h"
#include "str/str.h"
#define NGD_OE_UP    0x01u
#define NGD_OE_DOWN  0x02u
#define NGD_OE_RESET 0x04u
#define NGD_OE_STATE 0x08u
u32 ngd_omcid_event(struct ngd_state *s, const struct ngd_ub_ev *ev, u32 now_s);

/* ---- ngd.json ---- */ /*@ STATUS_SCHEMA.md §ngd */
/*@ TASKS #632 N2.7: the ubus connection as ngd.json `ubus` shows it (ngd_ubus.h struct ngd_ub_counts, copied by omci_ngd.c; the
 * events counted per type in NGD_UB_* order from mib.reset on) */
#define NGD_UB_EVENTS 2u
struct ngd_ub_view {
	bool up, subscribed;
	u32 connects, lost, sync_timeouts, objects, removed, bad;
	u32 events[NGD_UB_EVENTS];   /*@ mib_reset, olt_identity (W1224: the five TASKS #672 unsubscribed are removed) */
};

struct ngd_json_in {
	const struct ngd_state *st;
	s32 pid;
	/*@ the OMCI recording — omcid's own log since TASKS #632 N2.6 (src/common/omci_log.h; omio.h's ring until then): present,
	 * head (records ever written), the header's enabled (no log yet: gpon.onu.omci_record as last read) */
	u32 trace_present, trace_records, trace_enabled;
	const struct ngd_ub_view *ub;     /*@ TASKS #632 N2.7: the ubus connection (NULL: down, nothing counted) */
};
/*@ The document BODY: the envelope head and the "omci_ngd" section — everything but omng_env_close's tail.
 * ⛔ Publishes counters, flags and the OLT-G identity the OLT set (vendor id, equipment id, OLT version: decoded attributes, not
 * secrets): never any frame bytes.
 * What this daemon observes: state.last_pid / instances / resets / olts / last_reset_s, olt.* (from omcid's events), trace, ubus.
 * W1224 (user, 2026-11-11; STATUS_SCHEMA §2 rule 4): the members it wrote as constants after their data moved to OUR omcid or
 * went with TASKS #672 — the counters `omci` (omci_stats.json), the recipe cycle's and the datagrams' state keys, olt.override_*,
 * `cfg`, `olt_remote` (olt_requests.json remote_control), `engine` — are removed. */
void ngd_json_body(strbuf *sb, const struct ngd_json_in *in);

#endif
