/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_rb.h — the ubus API's two seams between omcid's rt world and libubus's world (TASKS #632 N1.0, DESIGN_N1_UBUS_API
 * §3.1 "the header-world rule"): stdint only, so both sides include it — sysglue/ubus_glue.c (libubus / libubox, the real
 * blobmsg), src/omcid/omcid_ubusapi.c (the rt side: the methods' work and their renderer) and the host unit test (a JSON
 * renderer of the same interface, test/omcid_test_api.c).
 *
 *   struct omcid_rb_ops   a REPLY / EVENT BUILDER: nested tables and arrays of named values. The glue backs it with a
 *                         libubox blob_buf (blobmsg); a host test with JSON text. mark/rewind lets a page drop the ME that
 *                         would take it past its byte budget (blob_buf / text: the tail cut back to the mark).
 *   struct omcid_api_req  ONE parsed ubus call of the object "omcid" (the glue's blobmsg policies checked the types; the rt
 *                         side checks the values), deferred to omcid's loop (ubus_defer_request) and answered by slot.
 */
#ifndef OMCID_RB_H
#define OMCID_RB_H
#include <stdbool.h>
#include <stdint.h>
#include "base/base.h"

struct omcid_rb_mark { uint32_t len, depth, first; };

struct omcid_rb_ops {
	void *u;
	void     (*table_open)(void *u, const char *name);     /* name NULL inside an array */
	void     (*table_close)(void *u);
	void     (*array_open)(void *u, const char *name);
	void     (*array_close)(void *u);
	void     (*u32)(void *u, const char *name, uint32_t v);
	void     (*s32)(void *u, const char *name, int32_t v);
	void     (*u64)(void *u, const char *name, uint64_t v);
	void     (*boolean)(void *u, const char *name, bool v);
	void     (*str)(void *u, const char *name, const char *s);
	void     (*hex)(void *u, const char *name, const uint8_t *p, uint32_t n);   /* lowercase hex, no separator */
	void     (*null)(void *u, const char *name);
	uint32_t (*size)(void *u);                              /* bytes of the reply built so far */
	void     (*mark)(void *u, struct omcid_rb_mark *m);
	void     (*rewind)(void *u, const struct omcid_rb_mark *m);
};

/*@ the document members' number and string conventions (omcid.json's `omcid` section = `status`; W906, W901 F10). A number
 * is typed by its VALUE, the rule the reply had while it was text parsed back (until W906): 0..2^32-1 -> u32, negative -> s32,
 * larger -> u64 — so a reader sees the same blobmsg types as before. A string that is NULL or empty is null (kstr's rule). */
static inline void omcid_rb_num(const struct omcid_rb_ops *rb, const char *n, int64_t v)
{
	if (v < 0)
		rb->s32(rb->u, n, (int32_t)v);
	else if (v <= 0xffffffffll)
		rb->u32(rb->u, n, (uint32_t)v);
	else
		rb->u64(rb->u, n, (uint64_t)v);
}
static inline void omcid_rb_unum(const struct omcid_rb_ops *rb, const char *n, uint64_t v)
{
	if (v <= 0xffffffffull)
		rb->u32(rb->u, n, (uint32_t)v);
	else
		rb->u64(rb->u, n, v);
}
static inline void omcid_rb_kstr(const struct omcid_rb_ops *rb, const char *n, const char *s)
{
	if (s && *s)
		rb->str(rb->u, n, s);
	else
		rb->null(rb->u, n);
}

/*@ the methods (DESIGN_N1_UBUS_API §2.2): the typed ones a PROGRAM calls (W906, TASKS #658 D3 — one way per thing: me.set /
 * me.create / me.delete / simulate and the W893 document methods went with no caller; a person writes with the command line's
 * meads / mec / med / rmr and reads the documents' files) and, since W914 (D3: ONE transport), `cli` — stock2's command line,
 * its FIFO pipe gone (src/common/omci_cli.h has the method's contract); reload / reregister keep their own request shape
 * (omcid_glue.h) */
enum {
	OMCID_API_STATUS = 1, OMCID_API_MIB_STATE, OMCID_API_MIB_DUMP, OMCID_API_ME_GET, OMCID_API_CLI,
	OMCID_API_SERVICES,                  /* the Service Map document (omcid_svc.h) */ /*@ TASKS #672 (W970 §2.1) */
	OMCID_API_TV,                        /* the TV / multicast overview (omcid_tv.h) */ /*@ W1150 */
	OMCID_API_OLT_ASKED,                 /* what the OLT asked and how it was answered (omcid_asked.h) */ /*@ W1158 (TASKS #738) */
	OMCID_API_PROFILE_EXPORT,            /* the applied profile as an export (omcid_profile.h) */ /*@ W1189 (TASKS #734) */
	OMCID_API_PROFILE_RESOLVE,           /* what the OLT would see with a DRAFT of the owner's identity options (ptext:
					      * the draft as JSON, src/common/omng_draft.h) — omcid_profile.h omcid_profile_draft_render */ /*@ W1230 */
	OMCID_API_UNIT_CELLS,                /*@ W1446 ED3: the cards that can take a unit value (omcid_present.h omcid_present_unit_render) */
	/*@ (TASKS #672, W975: policy.list / policy.test / policy.load and recipe.run / recipe.request went with the rules engine
	 *  and the recipe executor) */
	OMCID_API__N
};
#define OMCID_API_CLASSES_MAX 64u
#define OMCID_API_ATTRS_MAX   16u
#define OMCID_API_CURSOR_MAX  40u
#define OMCID_API_PAGE_MIN    4096u
#define OMCID_API_PAGE_MAX    786432u   /* under ubus's 1 MiB message with room for its framing */ /*@ §2.7 */
#define OMCID_API_PAGE_DEF    262144u
#define OMCID_API_SET_MAX     16384u    /* profile_resolve's draft as JSON text, at most (= omng_draft.h OMNG_DRAFT_TEXT_MAX:
					 * omcid_ubusapi.c asserts it) */ /*@ W1230 */

struct omcid_api_req {
	int      kind;                       /* OMCID_API_* */
	uint32_t slot;                       /* the deferred request's handle (omcid_glue_api_send) */
	uint32_t seq;                        /* the slot's request number (the queue's oldest-first order) */
	uint32_t have;                       /* OMCID_AH_* : which optional arguments were given */
	uint32_t cls, inst, interval;        /* me.get: class / instance / interval */
	uint32_t nattrs;                     /* me.get's attrs[] */
	uint32_t attrs[OMCID_API_ATTRS_MAX];
	uint32_t nclasses;                   /* mib.dump's classes[] */
	uint32_t classes[OMCID_API_CLASSES_MAX];
	uint32_t max_bytes;
	bool     values, meta;               /*@ mib.dump (D38, W815: mask_secret is gone — the API shows every value) */
	char     cursor[OMCID_API_CURSOR_MAX + 1];
	/*@ W914: cli {line} — the request in ptext / ptext_len (deferred: the glue keeps a copy) — or cli {more: T}, the next page
	 * of the long reply omcid keeps under ticket T. W1230: profile_resolve {set} — the draft object as JSON text in ptext (the
	 * glue formats the blobmsg table, at most OMNG_DRAFT_TEXT_MAX bytes) */
	const char *ptext;
	uint32_t ptext_len;
	uint32_t more;
	int      bad;                        /* the glue found a value it could not take (odd hex, too long, ...): the rt side
	                                      * answers {"ok": false, "error": "invalid", "detail": why} */
	char     why[64];
};
enum {
	OMCID_AH_CLS = 0x1, OMCID_AH_INST = 0x2,
	OMCID_AH_ATTRS = 0x20, OMCID_AH_INTERVAL = 0x40, OMCID_AH_CLASSES = 0x80, OMCID_AH_CURSOR = 0x100,
	OMCID_AH_LINE = 0x10000, OMCID_AH_MORE = 0x20000, OMCID_AH_SET = 0x40000,
};

/* the rt side's answer to a full queue ({"ok": false, "error": "busy"}; omcid_ubusapi.c) — called by the glue */
void omcid_api_busy(const struct omcid_rb_ops *rb);

/* the two notifying objects */ /*@ §2.3 / §2.4 */
enum { OMCID_EV_OBJ_MAIN = 0, OMCID_EV_OBJ_OMCI = 1, OMCID_EV_OBJ_N = 2 };
/* what the glue counts per object (status "events") */
struct omcid_ev_counts { uint32_t sent, dropped, failed, no_subscriber; uint32_t outq_unknown; };

#endif
