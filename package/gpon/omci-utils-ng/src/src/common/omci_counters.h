/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omci_counters.h — OUR omcid's OMCI counters (TASKS #632, W832, 2026-10-21): a struct in omcid's own memory, counted
 * by its OMCI hook (src/omcid/omcid_hook.c, at the two OMCI ioctls) and published in /var/run/omci-ng/omci_stats.json
 * (src/omcid/omcid_sys_stats.c; the renderer is src/omci_ngd/ngd_pure.c ngd_omci_json, which omci_ngd's ngd.json `omci` shares
 * with its neutral values — STATUS_SCHEMA §27 / §7).
 * Until W832 the counters were lib_hook's shared stats page, /var/run/omci-ng/stats (a 1024-byte file omci_ngd created and
 * clocked, mapped by the hook — src/omcid/hook/step3_page.{c,h} after TASKS #632 step 3); the counting rule below is that page's, moved
 * VERBATIM. Only the file's own words went (magic, version, bytes, the reserved words): nothing reads a layout any more.
 * Across an omcid restart in one boot the counters CONTINUE from the document the previous omcid published (the page survived
 * an omcid restart in tmpfs; omcid_sys_stats.c omcid_stats_init reads the document back and refuses anything its own renderer
 * would not write again byte for byte).
 *
 * dir[0] = downstream (OLT -> ONU, the event fifo, id 4); dir[1] = upstream (ONU -> OLT, the send ioctl, counted after the
 * driver returned >= 0). ⚠ "Accepted" is not "sent": outside O5 the driver drops an upstream OMCI message and still returns 0
 * (oracle mod_onu gpe_omci_send @0x24904-0x24928: PLOAM state != 5 -> debug print, return 0; our port mirrors it), and the
 * hook cannot tell, so such a message is counted as upstream (review W496 F9).
 * A message is counted when it has >= 8 bytes and device id 0x0A (baseline) or 0x0B (extended); otherwise short_msg /
 * other_dev. All counters are u32 and wrap (a reader takes differences modulo 2^32). Timestamps are clock_s as last set by
 * omcid's loop (omio_counters_clock: CLOCK_MONOTONIC seconds, once per loop pass — the hook reads no clock per message);
 * 0 = never. */
#ifndef OMCI_COUNTERS_H
#define OMCI_COUNTERS_H

#include "omci_wire.h"
#include "base/base.h"

/* ME classes counted by name; every other class goes to slot 0 ("other"). Slot i+1 = the i-th class of OMIO_ME_LIST. */
#define OMIO_ME_LIST 2, 7, 47, 84, 130, 131, 171, 256, 257, 262, 266, 268
#define OMIO_ME_NAMED 12u
#define OMIO_ME_SLOTS (OMIO_ME_NAMED + 1u)
#define OMIO_ME_CLASS_LIMIT 269u   /* the slot table covers class ids 0..268 */
/* per-slot counters: downstream requests by action, and upstream responses with a non-zero result for them */
#define OMIO_ME_CREATE 0u
#define OMIO_ME_DELETE 1u
#define OMIO_ME_SET    2u
#define OMIO_ME_ERR    3u

struct omio_dir_stats {
	u32 last_s;        /* clock_s when the last counted message passed */
	u32 extended;      /* messages with device id 0x0B (they are also in action[] / arak[]) */
	u32 arak[4];       /* by the AR/AK bits: [0] neither, [1] AK only (responses), [2] AR only (requests), [3] both */
	u32 action[32];    /* by the 5-bit message type (action) */
	u32 result[16];    /* responses (AK set, AR clear) of an OMIO_RESULT_ACTIONS action, by result code (low nibble) */
};

/*@ The error ring: the last OMIO_ERR_SLOTS responses with a non-zero result (the responses counted in dir[].result[1..15]),
 * in either direction. Writer (omcid_hook.c ring_put, only on such a response): n = err_head++; slot err[n % 16]; the three
 * data words and seq = 2n+2, which names the record. A reader (ngd_pure.c ngd_ring_read) takes record n only if its slot's seq
 * is 2n+2 (a slot of an earlier lap, or one never written, is skipped). omcid's one thread writes and reads them: no seqlock
 * since TASKS #658 F7 (W907). Never payload bytes. */
#define OMIO_ERR_SLOTS 16u
struct omio_err {
	u32 seq;       /* 2n+2 = record n; 0 = never written */
	u32 clock_s;   /* clock_s when the response passed */
	u32 me;        /* ME class << 16 | ME instance */
	u32 info;      /* direction (OMIO_DIR_*) << 16 | action (message type & 31) << 8 | result (1..15) */
};

/* created_s and clock_s FIRST: every other word is a counter (hook_test's per-message sums rely on it) */
struct omio_stats {
	u32 created_s;           /* CLOCK_MONOTONIC s when the first omcid of this boot started counting (carried across restarts) */
	u32 clock_s;             /* omcid's loop clock (omio_counters_clock); not published */
	u32 attaches;            /* omcid processes that counted in this boot (this one included) */
	u32 other_dev;           /* frames whose device id is neither 0x0A nor 0x0B (not counted further) */
	u32 short_msg;           /* frames under 8 bytes (not counted further) */
	u32 send_fail;           /* send ioctls that returned < 0 (the message is not counted) */
	u32 mib_reset;           /* downstream MIB reset requests (class 2, action 15) */
	u32 mib_reset_last_s;
	u32 mib_upload;          /* downstream MIB upload requests (class 2, action 13) */
	u32 mib_upload_last_s;
	struct omio_dir_stats dir[2];
	u32 me[OMIO_ME_SLOTS][4]; /* [slot][OMIO_ME_*] */
	u32 err_head;            /* error records claimed so far; record n lives in err[n % OMIO_ERR_SLOTS] */
	struct omio_err err[OMIO_ERR_SLOTS];
};

/* The slot of a class id: 1..OMIO_ME_NAMED for a listed class, 0 for any other. */
u32 omio_me_slot(u16 cls);

/* Count one message. msg/len = the OMCI message (no length word). O(1), no syscall, no allocation. s may not be NULL. */
void omio_count(struct omio_stats *s, u32 dir, const u8 *msg, u32 len);
/* Count one upstream exchange buffer {u32 length; u8 message[]} as passed to the send ioctl (exchange_len = the exchange's
 * length word). */
void omio_count_send(struct omio_stats *s, const u8 *p_data, u32 exchange_len);
/* the downstream element (p_data, n valid bytes) as the event FIFO delivers it (an id-4 frame, cut by its two length words; a
 * payload under 12 bytes = short_msg); s NULL = parse only */
void omio_count_recv(struct omio_stats *s, const u8 *p_data, u32 n);

#endif
