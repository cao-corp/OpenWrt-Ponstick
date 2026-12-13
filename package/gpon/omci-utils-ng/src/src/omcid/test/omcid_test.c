/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test.c — unit tests of the omcid skeleton's codec + MIB + dispatch IN ISOLATION (no real device).
 * Host x86_64 (+ ASan/UBSan) and MIPS under qemu. Mirrors src/omci_ngd/test/ngd_test.c (SAY / expect / main).
 *
 * It builds baseline OMCI request PDUs as bytes, feeds them to msg_handle against a freshly-initialised MIB, and
 * asserts the response bytes + result code + that MIB-Reset zeroed the data-sync; it proves the CRC-32 MIC
 * round-trips (parsing a built frame re-validates its MIC). No /dev/onu0 — omcid_api.c is not linked here.
 */
#include "omcid_test.h"
#include "omcid_equip.h"   /* OMCID_IOC_GTC_SERIAL_NUMBER_GET (ME 268 validate reads ONU-G through its getters) */
#include "omcid_library.h" /* the persona library the tests run with */ /*@ W1091 */
#include "omcid_profile.h" /* the tests' profile in force */ /*@ W1189 */
#include "omcid_config.h"
#include "omcid_sec.h"
#include "base/base.h"
#include "../../../tests/fmt4_shorthand.h"   /* the tests' device shorthand laid out as format 4 */ /*@ W1372 */
#include <string.h>
#include <stdlib.h>   /* getenv: OMCID_TEST_ONLY */
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>

int fails, checks;

/*@ OMCID_TEST_STOP=<text> (TASKS #834 part BL5: test/cli_mutants.py's early stop): the run ends at the FIRST failing check whose
 * FAIL line — its first line, as the harness splits the output — contains <text>: that line printed, then the summary (marked
 * "stopped"), exit 1 without the exit handlers (no leak scan of a run stopped half-way). Up to that check the run IS the whole
 * run, so its output is a prefix of the whole run's: a mutant the whole run catches by a check naming <text> is caught by the
 * same first check, and one it does not catch runs every test. Unset or empty: the whole run. */
static int stop_here(const char *name)
{
	static const char *stop;
	static int got;
	if (!got) {
		stop = getenv("OMCID_TEST_STOP");
		got = 1;
	}
	if (!stop || !*stop)
		return 0;
	size_t n = strcspn(name, "\r\n");
	char *line = malloc(n + 6);
	if (!line)
		return 0;
	memcpy(line, "FAIL ", 5);
	memcpy(line + 5, name, n);
	line[n + 5] = 0;
	int hit = strstr(line, stop) != NULL;
	free(line);
	return hit;
}

void expect(int cond, const char *name)
{
	checks++;
	if (!cond) {
		fails++;
		SAY("FAIL %s\n", name);
		if (stop_here(name)) {
			SAY("omcid_test: %d checks, %d failures (stopped at the first failing check naming OMCID_TEST_STOP)\n", checks,
			    fails);
			_exit(1);
		}
	}
}

struct fake_row *fake_row(struct cap *c, u32 id, u32 idx, bool create)
{
	for (u32 i = 0; i < ARRAY_LEN(c->rows); i++)
		if (c->rows[i].used && c->rows[i].id == id && c->rows[i].idx == idx)
			return &c->rows[i];
	if (!create)
		return NULL;
	for (u32 i = 0; i < ARRAY_LEN(c->rows); i++)
		if (!c->rows[i].used) {
			memset(&c->rows[i], 0, sizeof c->rows[i]);
			c->rows[i].used = true;
			c->rows[i].id = id;
			c->rows[i].idx = idx;
			return &c->rows[i];
		}
	return NULL;
}

int cap_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	struct cap *c = (struct cap *)ctx->dev_user;
	if (c->n < ARRAY_LEN(c->ev)) {
		struct cap_ev *e = &c->ev[c->n++];
		u32 k = size > sizeof e->buf ? (u32)sizeof e->buf : size;
		e->cmd = cmd;
		e->size = size;
		e->dev = CAP_ONU;
		memset(e->buf, 0, sizeof e->buf);
		memcpy(e->buf, data, k);
	}
	c->total++;
	if (!c->fake)
		return 0;   /* success, no device */
	if (cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET) {
		struct gpe_table_entry *t = (struct gpe_table_entry *)data;
		struct fake_row *r = fake_row(c, t->id, t->index, false);
		if (r)
			memcpy(t->data, r->data, sizeof t->data);
		else
			memset(t->data, 0, sizeof t->data);
	} else if (cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET) {
		struct gpe_table_entry *t = (struct gpe_table_entry *)data;
		struct fake_row *r = fake_row(c, t->id, t->index, true);
		if (r)
			memcpy(r->data, t->data, sizeof r->data);
	} else if (cmd == OMCID_IOC_GPE_GEM_PORT_GET) {
		struct gpe_gem_port *g = (struct gpe_gem_port *)data;
		for (u32 i = 0; i < c->nbind; i++)
			if (c->bind[i].gem_port_id == g->gem_port_id)
				g->gem_port_index = c->bind[i].gpix;
	}
	return 0;
}

/* /dev/optic0: recorded like cap_issue, tagged CAP_OPTIC; the fake table store is onu0's, so nothing is answered */
int cap_issue_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	struct cap *c = (struct cap *)ctx->dev_user;
	if (c->n < ARRAY_LEN(c->ev)) {
		struct cap_ev *e = &c->ev[c->n++];
		u32 k = size > sizeof e->buf ? (u32)sizeof e->buf : size;
		e->cmd = cmd;
		e->size = size;
		e->dev = CAP_OPTIC;
		memset(e->buf, 0, sizeof e->buf);
		memcpy(e->buf, data, k);
	}
	c->total++;
	return 0;
}

void cap_ctx(struct omci_ctx *ctx, struct mib *mib, struct cap *c)
{
	memset(ctx, 0, sizeof *ctx);
	ctx->onu_fd = ctx->onu_fd_nfc = ctx->optic_fd = ctx->optic_fd_nfc = -1;
	ctx->mib = mib;
	ctx->dev_issue = cap_issue;
	ctx->dev_issue_optic = cap_issue_optic;
	ctx->dev_user = c;
	memset(c, 0, sizeof *c);
}

void portmap_set(struct omci_ctx *ctx, u8 n, const u8 *map)
{
	memset(&ctx->portmap, 0, sizeof ctx->portmap);
	ctx->portmap.cnt_lport = n;
	for (u8 i = 0; i < n && i < sizeof ctx->portmap.map; i++)
		ctx->portmap.map[i] = map ? map[i] : i;
}

/* build a baseline request into buf48; returns its length (48) or <0 */
int mk_req(u8 *buf, u16 tci, u8 action, u16 cls, u16 inst, const u8 *content, u32 clen)
{
	u8 mt = (u8)(action | OMCI_MT_AR);      /* a request: AR set, AK clear */
	return omci_frame_baseline(buf, tci, mt, cls, inst, content, clen);
}

/* ------------------------------------------------------------------ the CRC-32 MIC round-trip */
static void t_mic(void)
{
	u8 f[OMCI_BASELINE_LEN];
	struct omci_msg m;
	u8 content[2];
	set_be16(content, 0x8000);
	expect(omci_frame_baseline(f, 0x1234, OMCI_ACT_GET | OMCI_MT_AR, 257, 0, content, 2) == OMCI_BASELINE_LEN,
	       "frame_baseline builds 48 bytes");
	/* a well-formed frame parses, and its MIC validates (round-trip) */
	expect(omci_parse(f, sizeof f, &m) == 0, "MIC round-trip: built frame parses");
	expect(m.tci == 0x1234 && m.class_id == 257 && m.instance == 0 && m.action == OMCI_ACT_GET &&
	       m.ar && !m.ak && m.dev_id == OMCI_DEV_BASELINE && !m.extended, "parse decodes header");
	expect(m.content_len == OMCI_BASELINE_CONTENT && get_be16(m.content) == 0x8000, "parse points at content");
	/*@ corrupt a content byte -> the recomputed MIC no longer matches -> FLAGGED, not rejected (framework 2026-10-13:
	 * stock2 never checks the MIC — msg_handle @0x4095b8; the harness's wrong-MIC control is answered) */
	f[10] ^= 0xFF;
	expect(omci_parse(f, sizeof f, &m) == 0 && m.mic_bad, "MIC detects a flipped content byte");
	f[10] ^= 0xFF;
	expect(omci_parse(f, sizeof f, &m) == 0 && !m.mic_bad, "un-flip restores the valid MIC");
	/* corrupt the MIC itself */
	f[OMCI_BASELINE_LEN - 1] ^= 0x01;
	expect(omci_parse(f, sizeof f, &m) == 0 && m.mic_bad, "MIC detects a flipped MIC byte");
	/* a bad device id is rejected before the MIC */
	f[OMCI_BASELINE_LEN - 1] ^= 0x01;
	f[3] = 0x0C;
	expect(omci_parse(f, sizeof f, &m) == -EPROTO, "unknown device id rejected");
}

/* ------------------------------------------------------------------ MIB build + data-sync */
static void t_mib_build(void)
{
	struct mib mib;
	mib_init(&mib);
	expect(mib.me_count == 3, "mib_init creates 3 default instances (2/256/257)");
	expect(mib_me_find(&mib, 2, 0) && mib_me_find(&mib, 256, 0) && mib_me_find(&mib, 257, 0),
	       "the three default singletons exist at instance 0");
	expect(mib_me_find(&mib, 257, 5) == NULL && mib_me_find(&mib, 999, 0) == NULL, "absent instance/class not found");
	expect(mib_data_sync_get(&mib) == 0, "a fresh MIB starts data-sync 0");

	/* the 1..255 wrap (skip 0) */
	mib.mib_data_sync = 255;
	mib_data_sync_bump(&mib);
	expect(mib_data_sync_get(&mib) == 1, "data-sync wraps 255 -> 1 (skips 0)");
	expect(mib.lock.depth == 0, "no lock left held");
}

/* ------------------------------------------------------------------ Set (bumps data-sync) + MIB-Reset (zeros it) */
static void t_set_and_reset(void)
{
	struct mib mib;
	u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX];
	u8 c[4];
	struct omci_msg r;
	int n;

	mib_init(&mib);

	/*@ Set ONU-G(256,0) attr 6 "Battery backup" (writable) = 1 -> a MIB change -> data-sync bumps */
	set_be16(c, 0x0400);   /* mask bit for attr 6 = 0x8000 >> 5 */
	c[2] = 0x01;
	mk_req(req, 0x0001, OMCI_ACT_SET, 256, 0, c, 3);
	n = msg_handle(NULL, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(n == OMCI_BASELINE_LEN, "Set response is a 48-byte baseline frame");
	expect(omci_parse(rsp, (u32)n, &r) == 0, "Set response parses (its MIC round-trips)");
	expect(r.action == OMCI_ACT_SET && r.ak && !r.ar && r.class_id == 256 && r.instance == 0,
	       "Set response: MT=Set|AK, echoes class/instance");
	expect(r.content[0] == OMCI_MR_OK, "Set result = 0");
	expect(mib_data_sync_get(&mib) == 1, "a successful Set bumped the data-sync to 1");
	/* the value was stored (read it back) */
	{
		struct me *me = mib_me_find(&mib, 256, 0);
		expect(me && me->data[28] == 1, "Battery backup stored at its offset");
	}

	/* MIB-Reset ONU-Data(2,0) -> tear down + defaults + data-sync 0 */
	mk_req(req, 0x0002, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0);
	n = msg_handle(NULL, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(n == OMCI_BASELINE_LEN, "MIB-Reset response is a 48-byte baseline frame");
	expect(omci_parse(rsp, (u32)n, &r) == 0, "MIB-Reset response parses");
	expect(r.action == OMCI_ACT_MIB_RESET && r.ak && r.class_id == 2 && r.content[0] == OMCI_MR_OK,
	       "MIB-Reset: MT=Reset|AK, result 0");
	expect(mib_data_sync_get(&mib) == 0, "MIB-Reset zeroed the data-sync");
	expect(mib.me_count == 3 && mib_me_find(&mib, 256, 0), "MIB-Reset re-created the defaults");
	/* the Set's value is gone after the reset */
	{
		struct me *me = mib_me_find(&mib, 256, 0);
		expect(me && me->data[28] == 0, "MIB-Reset cleared the ME data");
	}
}

/* ------------------------------------------------------------------ Get round-trips */
static void t_get(void)
{
	struct mib mib;
	u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX];
	u8 c[2];
	struct omci_msg r;
	int n;

	mib_init(&mib);

	/*@ Get ONU2-G(257,0) attr 6 "Total priority queue num" (default 8) */
	set_be16(c, 0x0400);   /* attr 6 */
	mk_req(req, 0x0010, OMCI_ACT_GET, 257, 0, c, 2);
	n = msg_handle(NULL, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(n == OMCI_BASELINE_LEN, "Get(ONU2-G) response is 48 bytes");
	expect(omci_parse(rsp, (u32)n, &r) == 0, "Get(ONU2-G) response parses (MIC round-trip)");
	expect(r.action == OMCI_ACT_GET && r.ak && r.class_id == 257 && r.instance == 0, "Get response header");
	expect(r.content[0] == OMCI_MR_OK, "Get result = 0");
	expect(get_be16(r.content + 1) == 0x0400, "Get response echoes the attribute mask");
	expect(get_be16(r.content + 3) == 0x0008, "Get(ONU2-G attr6) returns the default value 8");

	/*@ Get ONU-G(256,0) attr 1 "Vendor id" (default "HWTC") */
	set_be16(c, 0x8000);   /* attr 1 */
	mk_req(req, 0x0011, OMCI_ACT_GET, 256, 0, c, 2);
	n = msg_handle(NULL, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_OK, "Get(ONU-G vendor) ok");
	expect(get_be16(r.content + 1) == 0x8000 && memcmp(r.content + 3, "HWTC", 4) == 0,
	       "Get(ONU-G attr1) returns the vendor id");

	/* Get ONU-Data(2,0) attr 1 (the MIB data-sync, read from struct mib) */
	mib.mib_data_sync = 7;
	set_be16(c, 0x8000);
	mk_req(req, 0x0012, OMCI_ACT_GET, 2, 0, c, 2);
	n = msg_handle(NULL, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_OK && r.content[3] == 7,
	       "Get(ONU-Data data-sync) returns the live counter");
}

/* ------------------------------------------------------------------ error + drop paths */
static void t_errors(void)
{
	struct mib mib;
	u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX];
	u8 c[2];
	struct omci_msg r;
	int n;

	mib_init(&mib);

	/* unknown class */
	set_be16(c, 0x8000);
	mk_req(req, 1, OMCI_ACT_GET, 999, 0, c, 2);
	n = msg_handle(NULL, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_UNKNOWN_ME, "unknown class -> UNKNOWN_ME (4)");

	/* known class, unknown instance */
	mk_req(req, 2, OMCI_ACT_GET, 257, 9, c, 2);
	n = msg_handle(NULL, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_UNKNOWN_ME_INST,
	       "unknown instance -> UNKNOWN_ME_INST (5)");

	/* a supported class with no handler for the action: Create on ONU2-G */
	mk_req(req, 3, OMCI_ACT_CREATE, 257, 9, NULL, 0);
	n = msg_handle(NULL, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_NOT_SUPPORTED,
	       "Create on a non-creatable class -> NOT_SUPPORTED (2)");

	/* a response (AK set) is dropped with no reply */
	omci_frame_baseline(req, 5, OMCI_ACT_GET | OMCI_MT_AK, 257, 0, c, 2);
	expect(msg_handle(NULL, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp) == 0, "an AK frame is dropped (no reply)");

	/*@ a bad-MIC frame is ANSWERED like stock2's (framework 2026-10-13: no MIC check on receive) */
	mk_req(req, 6, OMCI_ACT_GET, 257, 0, c, 2);
	req[20] ^= 0xFF;   /* a content byte: invalidates the MIC */
	expect(msg_handle(NULL, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp) == OMCI_BASELINE_LEN,
	       "a bad-MIC frame is answered (stock2 does not check the MIC)");
}

/* ------------------------------------------------------------------ MIB-Upload snapshot */
static void t_mib_upload(void)
{
	struct mib mib;
	u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX];
	u8 c[2];
	struct omci_msg r;
	int n;

	mib_init(&mib);

	mk_req(req, 0x20, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0);
	n = msg_handle(NULL, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.action == OMCI_ACT_MIB_UPLOAD && r.ak,
	       "MIB-Upload response parses");
	/*@ (framework, 2026-10-13) a wide ME SPLITS across upload-nexts (stock2 mib_me_copy @0x40b998): ONU data 1, ONU-G 2
	 * (attrs 1-3, 4-9; 10-13 not at this OMCC version), ONU2-G 2 (attrs 1-5, 6-14) — the harness's stock2 stream */
	expect(get_be16(r.content) == 5, "MIB-Upload latched 5 entries (2/256/256/257/257)");

	/* upload-next 0 -> the first entry (class 2, instance 0) */
	set_be16(c, 0);
	mk_req(req, 0x21, OMCI_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 2);
	n = msg_handle(NULL, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && get_be16(r.content) == 2 && get_be16(r.content + 2) == 0,
	       "upload-next[0] = ONU-Data class 2 instance 0");

	/* upload-next 3 -> class 257 */
	set_be16(c, 3);
	mk_req(req, 0x22, OMCI_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 2);
	n = msg_handle(NULL, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && get_be16(r.content) == 257, "upload-next[3] = ONU2-G class 257");
}

/* ================================================================= GEM/T-CONT datapath group ======= */ /*@ #375 */

/*@ 262 T-CONT — the create/update SPLIT + destroy(alloc_id) (SPEC_me_handlers §262). */
static void t_tcont_split(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct cap cap;
	u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX], c[8];
	struct omci_msg r;
	int n;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	/* T-CONT is ONU-auto-created (no OLT Create); simulate the ONU instantiating instance 1 */
	expect(mib_me_create(&mib, 262, 1, NULL) != NULL, "T-CONT(262,1) auto-created");

	/* first Set: Policy(attr3)=2 + Alloc-id(attr1)=0x0100 -> me_update NOT initialized -> tcont_create(policy) */
	set_be16(c, 0xA000);        /* mask: attr1 (0x8000) + attr3 (0x2000) */
	c[2] = 0x01; c[3] = 0x00;   /* attr1 Alloc-id = 0x0100 */
	c[4] = 0x02;                /* attr3 Policy = 2 */
	mk_req(req, 0x01, OMCI_ACT_SET, 262, 1, c, 5);
	cap.n = 0;
	n = msg_handle(&ctx, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_OK, "T-CONT first Set -> result 0");
	expect(cap.n == 1 && cap.ev[0].cmd == OMCID_IOC_GPE_TCONT_CREATE && cap.ev[0].size == 8,
	       "T-CONT first Set issues TCONT_CREATE (8 B)");
	{
		const struct gpe_tcont_cfg *cfg = (const struct gpe_tcont_cfg *)cap.ev[0].buf;
		expect(cfg->epn == 1 && cfg->policy == 2, "TCONT_CREATE: epn=me_id&0xff, policy=2");
	}
	{
		struct me *me = mib_me_find(&mib, 262, 1);
		expect(me && me->data[0] == 0x01 && me->data[1] == 0x00 && me->data[3] == 0x02,
		       "T-CONT MIB stored alloc-id + policy");
		expect(me && (me->flags & OMCI_ME_F_INITIALIZED), "T-CONT initialized after first Set");
	}

	/*@ second Set: Alloc-id(attr1)=0x0101 -> me_update INITIALIZED -> omci_api_tcont_set: unmapped, so the 32-slot
	 * FIO_GPE_TCONT_GET walk (QoS group, stock2 @0x441bee). This shim answers every GET with zeros — no slot carries
	 * 0x101 or is free (0xff) — so OMCID-FIX(tcont no free slot) refuses instead of re-programming slot 31. The mapped /
	 * free-slot arms: test/omcid_test_qos.c. */
	set_be16(c, 0x8000);
	c[2] = 0x01; c[3] = 0x01;   /* 0x0101: a CHANGE (re-Setting the stored 0x0100 is a no-op, stock2 Set core 0x429f3a) */
	mk_req(req, 0x02, OMCI_ACT_SET, 262, 1, c, 4);
	cap.n = 0;
	n = msg_handle(&ctx, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x8000,
	       "T-CONT second Set, no free driver T-CONT -> the update fails: 3 + exec 0x8000 (stock2 Set core 0x42a03a)");
	expect(cap.n == 32 && cap.ev[0].cmd == OMCID_IOC_GPE_TCONT_GET && cap.ev[31].cmd == OMCID_IOC_GPE_TCONT_GET &&
	       ((const struct gpe_tcont *)cap.ev[31].buf)->tcont_idx == 31,
	       "T-CONT second Set walks TCONT_GET 0..31 and issues no TCONT_SET");

	/*@ a Set of Alloc-id = 0xffff: default_me_validate's limit for 262 attr 1 is 0..0xfff -> 3 + exec 0x8000, no update,
	 * no ioctl (DATA: the difffuzz replay of stock2, 2026-10-14: Set 262 alloc 0xffff -> 3; 0x00ff -> accepted) */
	set_be16(c, 0x8000);
	c[2] = 0xff; c[3] = 0xff;
	mk_req(req, 0x03, OMCI_ACT_SET, 262, 1, c, 4);
	cap.n = 0;
	n = msg_handle(&ctx, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x8000 &&
	       cap.n == 0, "T-CONT Set alloc=0xffff -> 3 + exec 0x8000 (outside 0..0xfff), no ioctl");
	/* Alloc-id 0x00ff on an unmapped T-CONT -> omci_api_tcont_delete: nothing to delete, no ioctl, success */
	c[2] = 0x00; c[3] = 0xff;
	mk_req(req, 0x04, OMCI_ACT_SET, 262, 1, c, 4);
	cap.n = 0;
	n = msg_handle(&ctx, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_OK && cap.n == 0,
	       "T-CONT Set alloc=0x00ff, unmapped -> success, no ioctl (stock2 tcont_delete @0x441dbe)");
}

/*@ 268 GEM port network CTP — Create (set-by-create), pointing at a T-CONT (SPEC_me_handlers §268). */
static void t_gemctp(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct cap cap;
	u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX], c[16];
	struct omci_msg r;
	int n;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	expect(mib_me_create(&mib, 262, 1, NULL) != NULL, "T-CONT(262,1) for the CTP to point at");
	/*@ the base's ONU-G traffic management option is 1: a bidirectional CTP needs a scheduler on its T-CONT with a
	 * priority queue (the QoS group's option-1 allocator, stock2 @0x417756) */
	{
		struct me *s = mib_me_create(&mib, 278, 0xff00, NULL), *q = mib_me_create(&mib, 277, 0x8000, NULL);
		expect(s && q, "scheduler 0xff00 + priority queue 0x8000 for the allocator");
		if (s && q) {
			s->data[1] = 1;                          /* T-CONT ptr 1 */
			q->data[13] = 0xff; q->data[14] = 0x00;  /* traffic scheduler ptr 0xff00 */
		}
	}

	/*@ Create GEM-CTP(268,1): set-by-create attrs 1,2,3,4,5,7,9 in number order (13 B) */
	c[0] = 0x01; c[1] = 0x01;   /* attr1 Port id value = 0x0101 */
	c[2] = 0x00; c[3] = 0x01;   /* attr2 T-CONT ptr = 1 */
	c[4] = 0x03;                /* attr3 Direction = 3 (bidir) */
	c[5] = 0x80; c[6] = 0x01;   /* attr4 Traffic manage ptr US */
	c[7] = 0xFF; c[8] = 0xFF;   /* attr5 Traffic desc prof ptr US */
	c[9] = 0x80; c[10] = 0x02;  /* attr7 Priority queue ptr DS */
	c[11] = 0xFF; c[12] = 0xFF; /* attr9 Traffic desc prof ptr DS */
	mk_req(req, 0x10, OMCI_ACT_CREATE, 268, 1, c, 13);
	cap.n = 0;
	n = msg_handle(&ctx, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_OK, "GEM-CTP Create -> result 0");
	expect(mib_me_find(&mib, 268, 1) != NULL, "GEM-CTP(268,1) instance created");
	/*@ the validate reads ONU-G attr 4 through me_attr_get (stock2 @0x417998): a whole-ME read, so ONU-G's vendor-id and
	 * serial-number getters each read the GTC serial number first (#375 phase 3, r604 k215: stock2's two
	 * FIO_GTC_SERIAL_NUMBER_GET before the GEM port) */
	expect(cap.n >= 3 && cap.ev[0].cmd == OMCID_IOC_GTC_SERIAL_NUMBER_GET && cap.ev[0].size == 8 &&
	       cap.ev[1].cmd == OMCID_IOC_GTC_SERIAL_NUMBER_GET && cap.ev[1].size == 8,
	       "GEM-CTP Create: the validate's ONU-G read issues GTC_SERIAL_NUMBER_GET twice, first");
	/*@ stock2 @0x43b4a2: GEM_PORT_GET by id next — this shim answers success, so the port counts as "already defined"
	 * and no GEM_PORT_ADD follows (the ADD arm: test/omcid_test_qos.c) */
	expect(cap.n >= 3 && cap.ev[2].cmd == OMCID_IOC_GPE_GEM_PORT_GET && cap.ev[2].size == 28,
	       "GEM-CTP Create issues GEM_PORT_GET (28 B) after the ONU-G read");
	{
		const struct gpe_gem_port *g = (const struct gpe_gem_port *)cap.ev[2].buf;
		expect(g->gem_port_id == 0x0101, "GEM_PORT_GET: gem_port_id=0x0101");
	}
	{
		struct me *me = mib_me_find(&mib, 268, 1);
		expect(me && me->data[0] == 0x01 && me->data[1] == 0x01 && me->data[4] == 0x03,
		       "GEM-CTP MIB stored port-id + direction");
		expect(me && get_be16(me->data + 2) == 1, "GEM-CTP tcont_ptr stored = 1");
		expect(me && mib_me_find(&mib, 262, get_be16(me->data + 2)) != NULL,
		       "GEM-CTP tcont_ptr resolves to an existing T-CONT");
	}
}

/*@ 266 GEM interworking TP — Create; gem_port_id resolved from the referenced GEM-CTP (SPEC_me_handlers §266). */
static void t_gemiwtp(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct cap cap;
	u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX], c[16], cc[16];
	struct omci_msg r;
	int n;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	(void)mib_me_create(&mib, 262, 1, NULL);   /*@ the T-CONT the CTP points at (stock2 validate @0x4179c8) */
	/*@ a GEM-CTP(268,5) with Port id 0x0140 for the IWTP to reference */
	cc[0] = 0x01; cc[1] = 0x40;   /* attr1 Port id = 0x0140 */
	cc[2] = 0x00; cc[3] = 0x01;   /* attr2 T-CONT ptr */
	cc[4] = 0x01;                 /* attr3 Direction = US */
	cc[5] = 0xFF; cc[6] = 0xFF;   /* attr4 */
	cc[7] = 0xFF; cc[8] = 0xFF;   /* attr5 */
	cc[9] = 0xFF; cc[10] = 0xFF;  /* attr7 */
	cc[11] = 0xFF; cc[12] = 0xFF; /* attr9 */
	mk_req(req, 0x40, OMCI_ACT_CREATE, 268, 5, cc, 13);
	msg_handle(&ctx, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);

	/*@ Create GEM-IWTP(266,5): set-by-create attrs 1,2,3,4,7 in number order (9 B) */
	cap.n = 0;
	c[0] = 0x00; c[1] = 0x05;   /* attr1 GEM-CTP ptr = 5 */
	c[2] = 0x01;                /* attr2 Interworking option = 1 (bridge) */
	c[3] = 0x00; c[4] = 0x02;   /* attr3 Service profile ptr = 2 */
	c[5] = 0x00; c[6] = 0x00;   /* attr4 Interworking TP ptr = 0 */
	c[7] = 0x00; c[8] = 0x00;   /* attr7 GAL profile ptr = 0 */
	mk_req(req, 0x41, OMCI_ACT_CREATE, 266, 5, c, 9);
	n = msg_handle(&ctx, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_OK, "GEM-IWTP Create -> result 0");
	expect(mib_me_find(&mib, 266, 5) != NULL, "GEM-IWTP(266,5) instance created");
	expect(cap.n == 3 && cap.ev[0].cmd == OMCID_IOC_GPE_GEM_PORT_GET && cap.ev[0].size == 28,
	       "GEM-IWTP Create issues GEM_PORT_GET (28 B), then the loop leg (DS row read + LOOP_CFG_SET, omcid_test_gemloop.c)");
	{
		const struct gpe_gem_port *g = (const struct gpe_gem_port *)cap.ev[0].buf;
		expect(g->gem_port_id == 0x0140, "GEM-IWTP resolved gem_port_id 0x0140 from the referenced CTP");
	}
	{
		struct me *me = mib_me_find(&mib, 266, 5);
		expect(me && me->data[2] == 0x01, "GEM-IWTP MIB stored interworking option = 1");
	}
}

/*@ 272 GAL Ethernet profile — Create stores the attribute and drives NOTHING (stock2's Create runs the class init only,
 * 272's init 0x416f04 is trace-only; #375 phase 3, wacke r604 k210); a Set reaches the update (0x416f34) -> the
 * GPE_CFG_GET alone (a successful GET ends it, stock2 0x43b076: the OLT's value is never applied) + the 4095 payload cap
 * (stock2's cap global 0x4a2fa0 = 0x0fff); after a FAILED GET nothing either (OMCID-FIX(gal cfg get fail)). */
static int gal_issue_get_fails(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	int rc = cap_issue(ctx, cmd, data, size);   /* recorded as usual */
	return cmd == OMCID_IOC_GPE_CFG_GET ? -1 : rc;
}

static void t_gal(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct cap cap;
	u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX], c[8];
	struct omci_msg r;
	struct me *me;
	int n;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	/* Create GAL(272,1): set-by-create attr1 Maximum GEM payload size = 0x0800 (2048) */
	c[0] = 0x08; c[1] = 0x00;
	mk_req(req, 0x30, OMCI_ACT_CREATE, 272, 1, c, 2);
	cap.n = 0;
	cap.total = 0;
	n = msg_handle(&ctx, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_OK, "GAL Create -> result 0");
	me = mib_me_find(&mib, 272, 1);
	expect(me != NULL && get_be16(me->data) == 2048, "GAL(272,1) instance created, attr1 = 2048 stored");
	expect(cap.total == 0, "GAL Create issues NO ioctl (stock2 create runs 272's trace-only init 0x416f04, no update)");

	/* a Set of attr1 = 0x0640 (1600) -> me_update -> CFG_GET only (stock2 0x43b076: success -> return 0, no SET) */
	set_be16(c, 0x8000); c[2] = 0x06; c[3] = 0x40;
	mk_req(req, 0x32, OMCI_ACT_SET, 272, 1, c, 4);
	cap.n = 0;
	n = msg_handle(&ctx, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_OK, "GAL Set -> result 0");
	expect(cap.n == 1 && cap.ev[0].cmd == OMCID_IOC_GPE_CFG_GET && cap.ev[0].size == 32,
	       "GAL Set issues CFG_GET alone (32 B): the OLT's payload size is never applied, as stock2");
	expect(get_be16(mib_me_find(&mib, 272, 1)->data) == 1600, "GAL Set stores attr1 = 1600 in the MIB");
	/*@ Nokia's 48 (anime4000's OLT): stored, the hardware untouched */
	set_be16(c, 0x8000); c[2] = 0x00; c[3] = 0x30;
	mk_req(req, 0x33, OMCI_ACT_SET, 272, 1, c, 4);
	cap.n = 0;
	n = msg_handle(&ctx, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_OK && cap.n == 1 &&
	       cap.ev[0].cmd == OMCID_IOC_GPE_CFG_GET, "GAL Set 48 -> 0, CFG_GET alone, no CFG_SET");
	/*@ OMCID-FIX(gal cfg get fail): the GET fails -> its error, no SET (stock2 SETs the zeroed buffer @0x43b086) */
	ctx.dev_issue = gal_issue_get_fails;
	set_be16(c, 0x8000); c[2] = 0x06; c[3] = 0x40;
	mk_req(req, 0x34, OMCI_ACT_SET, 272, 1, c, 4);
	cap.n = 0;
	n = msg_handle(&ctx, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] != OMCI_MR_OK && cap.n == 1 &&
	       cap.ev[0].cmd == OMCID_IOC_GPE_CFG_GET, "GAL Set with a failing CFG_GET -> an error, no CFG_SET");
	ctx.dev_issue = cap_issue;

	/* a Set of a payload size over the 4095 cap -> no ioctl at all (4.5.0 gn_gem_payload_size_max) */
	set_be16(c, 0x8000); c[2] = 0x20; c[3] = 0x00;   /* Set attr1 = 0x2000 (8192) */
	mk_req(req, 0x31, OMCI_ACT_SET, 272, 1, c, 4);
	cap.n = 0;
	n = msg_handle(&ctx, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp);
	expect(omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == OMCI_MR_OK, "GAL over-cap Set -> result 0");
	expect(cap.n == 0, "GAL payload > 4095 issues no ioctl (cap)");
}

/*@ ================================================================= MAC-bridge group (#375 handler group 2) == */

/* one request through msg_handle; the parsed response in *r (0 on success) */
int xfer(struct omci_ctx *ctx, struct mib *mib, u16 tci, u8 action, u16 cls, u16 inst,
		const u8 *content, u32 clen, u8 *rsp, struct omci_msg *r)
{
	u8 req[OMCI_BASELINE_LEN];
	int n;
	if (mk_req(req, tci, action, cls, inst, content, clen) != OMCI_BASELINE_LEN)
		return -1;
	n = msg_handle(ctx, mib, req, OMCI_BASELINE_LEN, rsp, OMCI_FRAME_MAX);
	if (n <= 0)
		return -1;
	return omci_parse(rsp, (u32)n, r);
}

const struct gpe_table_entry *ev_tbl(const struct cap *c, u32 i)
{
	return (const struct gpe_table_entry *)c->ev[i].buf;
}

u32 rowget(struct cap *c, u32 id, u32 idx, u32 w, u32 shift, u32 mask)
{
	struct fake_row *r = fake_row(c, id, idx, false);
	return r ? (r->data[w] >> shift) & mask : 0xdeadbeefu;
}

u32 row_egress(struct cap *c, u32 bridge_idx, u32 slot)
{
	struct fake_row *r = fake_row(c, OMCID_GPE_TBL_BRIDGE, bridge_idx, false);
	return r ? (r->data[5 - slot / 4] >> ((slot % 4) * 8)) & 0x7fu : 0xdeadbeefu;
}

/* a GEM port network CTP + GEM interworking TP pair (group 1), the IWTP bridged (option 1) to service profile 1; the
 * fake driver answers GEM_PORT_GET with gpix, and the US GEM row is marked valid (a provisioned upstream GEM port) */
void mk_gem_pair(struct omci_ctx *ctx, struct mib *mib, struct cap *cap, u16 inst, u16 port_id, u32 gpix)
{
	u8 rsp[OMCI_FRAME_MAX], c[16];
	struct omci_msg r;
	struct fake_row *us;
	struct me *m;
	/*@ the QoS context a bidirectional CTP needs under the base's traffic management option 1 (QoS group: stock2's
	 * validate wants T-CONT 1, and the option-1 allocator @0x417756 a scheduler on it with priority queues) — created
	 * as bare MIB records, like a template would; a second call finds them in place */
	(void)mib_me_create(mib, 262, 1, NULL);
	if ((m = mib_me_create(mib, 278, 0xff00, NULL)) != NULL)
		m->data[1] = 1;                                  /* T-CONT ptr 1 */
	for (u16 q = 0; q < 8; q++)
		if ((m = mib_me_create(mib, 277, (u16)(0x8000 + q), NULL)) != NULL) {
			m->data[13] = 0xff; m->data[14] = 0x00;  /* traffic scheduler ptr 0xff00 */
		}
	cap->bind[cap->nbind].gem_port_id = port_id;
	cap->bind[cap->nbind].gpix = gpix;
	cap->nbind++;
	us = fake_row(cap, OMCID_GPE_TBL_US_GEM_PORT, gpix, true);
	us->data[1] |= 1u << 31;                             /* USG_VALID */
	set_be16(c, port_id); set_be16(c + 2, 1); c[4] = 3;  /* port id, T-CONT ptr 1, bidirectional */
	set_be16(c + 5, 0xffff); set_be16(c + 7, 0xffff); set_be16(c + 9, 0xffff); set_be16(c + 11, 0xffff);
	xfer(ctx, mib, 0x700, OMCI_ACT_CREATE, 268, inst, c, 13, rsp, &r);
	set_be16(c, inst); c[2] = 1; set_be16(c + 3, 1); set_be16(c + 5, 0); set_be16(c + 7, 0);
	xfer(ctx, mib, 0x701, OMCI_ACT_CREATE, 266, inst, c, 9, rsp, &r);
}

/* ME 45 Create content: attrs 1-10 (17 B) */
void msbp_content(u8 *c, u8 learning, u8 port_bridging, u16 prio, u8 depth, u32 aging)
{
	memset(c, 0, 17);
	c[1] = learning; c[2] = port_bridging;
	set_be16(c + 3, prio); set_be16(c + 5, 0x1400); set_be16(c + 7, 0x0200); set_be16(c + 9, 0x0f00);
	c[12] = depth;
	c[13] = (u8)(aging >> 24); c[14] = (u8)(aging >> 16); c[15] = (u8)(aging >> 8); c[16] = (u8)aging;
}

/* ME 47 Create content: attrs 1-9 then 13 (14 B) */
void mbpcd_content(u8 *c, u16 bridge, u8 tp_type, u16 tp_ptr, u8 depth)
{
	memset(c, 0, 14);
	set_be16(c, bridge); c[2] = 1; c[3] = tp_type; set_be16(c + 4, tp_ptr);
	c[11] = 1;          /* encapsulation method */
	c[13] = depth;      /* attr 13 MAC learning depth */
}

/* ME 130 Create content: attrs 1-10, 12, 13 (21 B) */
void d1pm_content(u8 *c, u16 tp_ptr, const u16 itp[8], u8 unmarked, u8 dflt, u8 tp_type)
{
	set_be16(c, tp_ptr);
	for (u32 i = 0; i < 8; i++)
		set_be16(c + 2 + 2 * i, itp[i]);
	c[18] = unmarked; c[19] = dflt; c[20] = tp_type;
}

/* the mapper on its own: lowest free index, explicit pins, conflicts, removal */
static void t_mapper(void)
{
	struct omci_ctx ctx;
	struct mib mib;
	struct cap cap;
	u32 idx = 99, id = 0;
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	expect(omci_map_id_map(&ctx, OMCI_MAP_MACBRIDGE, 0x0101, &idx) == OMCI_API_SUCCESS && idx == 0,
	       "mapper: first id_map takes index 0");
	expect(omci_map_explicit(&ctx, OMCI_MAP_MACBRIDGE, 0x8000, 7) == OMCI_API_SUCCESS, "mapper: explicit pin 7");
	expect(omci_map_id_map(&ctx, OMCI_MAP_MACBRIDGE, 0x0102, &idx) == OMCI_API_SUCCESS && idx == 1,
	       "mapper: next id_map takes the lowest free index 1");
	expect(omci_map_id_map(&ctx, OMCI_MAP_MACBRIDGE, 0x0101, &idx) == OMCI_API_ERROR,
	       "mapper: an id already mapped is an error (4.5.0 id_map)");
	expect(omci_map_explicit(&ctx, OMCI_MAP_MACBRIDGE, 0x0200, 1) == OMCI_API_ERROR,
	       "mapper: explicit onto a taken index is an error");
	expect(omci_map_explicit(&ctx, OMCI_MAP_MACBRIDGE, 0x0200, 8) == OMCI_API_ERROR,
	       "mapper: explicit beyond the 8 bridges is an error");
	expect(omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGE, 0x0999, &idx) == OMCI_API_NOT_FOUND,
	       "mapper: a miss is OMCI_API_NOT_FOUND (-2)");
	expect(omci_map_id_get(&ctx, OMCI_MAP_MACBRIDGE, &id, 7) == OMCI_API_SUCCESS && id == 0x8000,
	       "mapper: id_get by index");
	expect(omci_map_id_remove(&ctx, OMCI_MAP_MACBRIDGE, 0x0101) == OMCI_API_SUCCESS &&
	       omci_map_id_map(&ctx, OMCI_MAP_MACBRIDGE, 0x0103, &idx) == OMCI_API_SUCCESS && idx == 0,
	       "mapper: a removed index is reused (lowest free)");
	for (u32 i = 0; i < 6; i++)
		(void)omci_map_id_map(&ctx, OMCI_MAP_MACBRIDGE, 0x0300 + i, &idx);
	expect(omci_map_id_map(&ctx, OMCI_MAP_MACBRIDGE, 0x0400, &idx) == OMCI_API_ERROR,
	       "mapper: the 9th bridge has no index (0..7 only)");
	omci_api_mapper_reset(&ctx);
	expect(omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGE, 0x8000, &idx) == OMCI_API_NOT_FOUND,
	       "mapper: reset empties every map");
	/* the bridge-port range is the driver's capability (stock2 0x4344d0: api+5188 - 1), not a constant */
	ctx.run.cap[OMCID_CAP_MAX_BRIDGE_PORT] = 3;
	for (u32 i = 0; i < 3; i++)
		expect(omci_map_id_map(&ctx, OMCI_MAP_MACBRIDGEPORT, 0x0201 + i, &idx) == OMCI_API_SUCCESS && idx == i,
		       "mapper: bridge ports take 0..max_bridge_port-1");
	expect(omci_map_id_map(&ctx, OMCI_MAP_MACBRIDGEPORT, 0x0204, &idx) == OMCI_API_ERROR,
	       "mapper: no bridge-port index past capability max_bridge_port - 1 (stock2 0x4344d0)");
	expect(omci_map_explicit(&ctx, OMCI_MAP_MACBRIDGEPORT, 0x0205, 3) == OMCI_API_ERROR,
	       "mapper: an explicit bridge-port index past the capability range is refused");
	ctx.run.cap[OMCID_CAP_MAX_BRIDGE_PORT] = 88;   /* our driver's answer (and the exec-diff fake's) */
	expect(omci_map_explicit(&ctx, OMCI_MAP_MACBRIDGEPORT, 0x0205, 87) == OMCI_API_SUCCESS &&
	       omci_map_explicit(&ctx, OMCI_MAP_MACBRIDGEPORT, 0x0206, 88) == OMCI_API_ERROR,
	       "mapper: with max_bridge_port 88 the bridge-port range is 0..87");
}

/* 45 Create -> bridge init + data + aging, and the auto-created child 46; 46 Get (priority from 45, port count) */
static void t_bridge_45(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct cap cap;
	u8 req[OMCI_BASELINE_LEN], rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	u32 idx = 99;
	bool all127 = true;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	msbp_content(c, 0, 0, 0x8000, 0, 0);   /* learning off; aging 0 -> the 300-s default */
	expect(xfer(&ctx, &mib, 0x45, OMCI_ACT_CREATE, 45, 0x0001, c, 17, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "45 Create -> result 0");
	expect(get_be16(r.content + 1) == 0, "45 Create response: attribute execution mask 0");
	expect(mib_me_find(&mib, 45, 1) != NULL, "45: instance created");
	expect(mib_me_find(&mib, 46, 1) != NULL, "45 Create auto-created its child 46 (same instance)");
	expect(omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGE, 1, &idx) == OMCI_API_SUCCESS && idx == 0,
	       "45: bridge mapped to index 0 (lowest free)");
	expect(cap.total == 38, "45 Create: 38 ioctls (bridge row GET+SET, 34 well-known MC deletes, bridge_get, AGING_TIME_SET)");
	expect(cap.ev[0].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET && cap.ev[0].size == 16u + OMCID_GPE_SZ_BRIDGE &&
	       ev_tbl(&cap, 0)->id == OMCID_GPE_TBL_BRIDGE && ev_tbl(&cap, 0)->index == 0 &&
	       ev_tbl(&cap, 0)->instance == 1, "bridge_init reads the BRIDGE row (PE table: instance 1; length 16 + 32, stock2 @0x444116)");
	expect(cap.ev[1].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET && ev_tbl(&cap, 1)->id == OMCID_GPE_TBL_BRIDGE &&
	       ev_tbl(&cap, 1)->instance == 0x3f, "bridge_init writes it back (PE table: instance 0x3F)");
	for (u32 i = 0; i < 16; i++)
		all127 = all127 && row_egress(&cap, 0, i) == 127;
	expect(all127 && rowget(&cap, OMCID_GPE_TBL_BRIDGE, 0, BR_FLOODING_EN) == 0,
	       "bridge row: flooding off, all 16 egress indexes 127");
	/* ev[2..35]: bridge_init's well-known multicast deletes (stock2 0x444608-0x44475c; asserted in omcid_test_wkmc.c) */
	expect(cap.ev[36].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET && ev_tbl(&cap, 36)->id == OMCID_GPE_TBL_BRIDGE,
	       "mac_bridge_data_set reads the bridge's flooding list");
	expect(cap.ev[37].cmd == OMCID_IOC_GPE_AGING_TIME_SET && cap.ev[37].size == 4 &&
	       *(const u32 *)cap.ev[37].buf == 300, "AGING_TIME_SET with aging 0 -> 300");
	expect(ctx.api.bridge[0].valid && ctx.api.bridge[0].learning_ind == 0, "bridge data stored + valid");
	expect(mib_data_sync_get(&mib) == 1, "45 Create bumped the data-sync once");

	/* Set attr 10 aging 1000 -> AGING_TIME_SET 1000 */
	set_be16(c, 0x0040); c[2] = 0; c[3] = 0; c[4] = 0x03; c[5] = 0xe8;
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x46, OMCI_ACT_SET, 45, 1, c, 6, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "45 Set aging -> result 0");
	expect(cap.total == 2 && cap.ev[1].cmd == OMCID_IOC_GPE_AGING_TIME_SET && *(const u32 *)cap.ev[1].buf == 1000,
	       "45 Set: bridge_get + AGING_TIME_SET 1000");

	/* 46 Get: attr 2 = 45's attr 4 priority; attr 5 = bridge-port count (128 bridge-port reads) — the whole ME read once
	 * per requested attribute (stock2 get_handle_helper 0x429aec), so two requested attributes cost 256 reads */
	set_be16(c, 0x4800);
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x47, OMCI_ACT_GET, 46, 1, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "46 Get -> result 0");
	expect(get_be16(r.content + 3) == 0x8000 && r.content[5] == 0, "46 Get: priority from 45 (0x8000), port count 0");
	expect(cap.total == 256 && cap.ev[0].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET &&
	       ev_tbl(&cap, 0)->id == OMCID_GPE_TBL_BRIDGE_PORT, "46 port count reads the 128 bridge-port rows, once per attribute");
	/* 46 is read-only */
	set_be16(c, 0x0800); c[2] = 5;
	expect(xfer(&ctx, &mib, 0x48, OMCI_ACT_SET, 46, 1, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED &&
	       get_be16(r.content + 3) == 0x0800, "46 Set -> ATTR_FAILED with the attribute in the execution mask");
	/* 46 is not OLT-creatable */
	expect(xfer(&ctx, &mib, 0x49, OMCI_ACT_CREATE, 46, 2, NULL, 0, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_NOT_SUPPORTED, "46 Create -> NOT_SUPPORTED");

	/* Delete 45 -> unmapped, child 46 gone, no ioctl (stock's destroy is mapper-only) */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x4a, OMCI_ACT_DELETE, 45, 1, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "45 Delete -> result 0");
	expect(!mib_me_find(&mib, 45, 1) && !mib_me_find(&mib, 46, 1), "45 Delete removed 45 and its child 46");
	expect(omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGE, 1, &idx) == OMCI_API_NOT_FOUND && !ctx.api.bridge[0].valid,
	       "45 Delete released the bridge index and its data");
	expect(cap.total == 0, "45 Delete issues no ioctl");

	/*@ the 7.5.1 reserved instance 0x8000 -> bridge 7, egress index i in slot i */
	msbp_content(c, 0, 0, 0, 0, 300);
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x4b, OMCI_ACT_CREATE, 45, 0x8000, c, 17, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "45 Create 0x8000 -> result 0");
	expect(omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGE, 0x8000, &idx) == OMCI_API_SUCCESS && idx == 7,
	       "45 0x8000 pinned to bridge 7");
	expect(row_egress(&cap, 7, 0) == 0 && row_egress(&cap, 7, 5) == 5 && row_egress(&cap, 7, 15) == 15,
	       "bridge 7 (internal): egress index i in slot i");

	/* MIB reset empties the maps: the same instance can be created again */
	mk_req(req, 0x4c, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0);
	expect(msg_handle(&ctx, &mib, req, OMCI_BASELINE_LEN, rsp, sizeof rsp) > 0 &&
	       omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGE, 0x8000, &idx) == OMCI_API_NOT_FOUND,
	       "MIB-Reset emptied the bridge map");
	msbp_content(c, 0, 0, 0, 0, 300);
	expect(xfer(&ctx, &mib, 0x4d, OMCI_ACT_CREATE, 45, 0x8000, c, 17, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "45 re-created after MIB-Reset -> result 0 (no stale 'already mapped')");

	/* no ctx (no omci_api state, no device): every bridge Create fails cleanly, nothing left behind */
	{
		struct mib m2;
		u16 itp[8] = { 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff };
		mib_init(&m2);
		msbp_content(c, 0, 0, 0, 0, 0);
		expect(xfer(NULL, &m2, 0x4e, OMCI_ACT_CREATE, 45, 1, c, 17, rsp, &r) == 0 &&
		       r.content[0] == OMCI_MR_PROC_ERR && !mib_me_find(&m2, 45, 1) && !mib_me_find(&m2, 46, 1),
		       "no ctx: 45 Create -> PROC_ERR, no 45/46 left");
		mbpcd_content(c, 1, 5, 5, 0);
		expect(xfer(NULL, &m2, 0x4f, OMCI_ACT_CREATE, 47, 1, c, 14, rsp, &r) == 0 &&
		       r.content[0] == OMCI_MR_PROC_ERR && !mib_me_find(&m2, 47, 1), "no ctx: 47 Create -> PROC_ERR");
		d1pm_content(c, 0xffff, itp, 1, 0, 0);
		expect(xfer(NULL, &m2, 0x50, OMCI_ACT_CREATE, 130, 1, c, 21, rsp, &r) == 0 &&
		       r.content[0] == OMCI_MR_PROC_ERR && !mib_me_find(&m2, 130, 1), "no ctx: 130 Create -> PROC_ERR");
		expect(m2.me_count == 3, "no ctx: only the 3 default MEs remain");
	}
}

/* 47 with a GEM interworking TP (tp_type 5): the whole bridge-port chain, then Delete */
static void t_bridge_47_gem(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	u32 idx = 99;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	mk_gem_pair(&ctx, &mib, &cap, 5, 0x0140, 9);
	expect(omci_map_index_get(&ctx, OMCI_MAP_GEMITP_GPIX, 5, &idx) == OMCI_API_SUCCESS && idx == 9,
	       "GEM-IWTP Create bound IWTP 5 -> gpix 9 (stock2 explicit_map @0x43b1da)");
	msbp_content(c, 1, 1, 0, 0x10, 0);   /* learning on, port bridging on, depth 16 */
	xfer(&ctx, &mib, 0x50, OMCI_ACT_CREATE, 45, 1, c, 17, rsp, &r);

	mbpcd_content(c, 1, 5, 5, 8);        /* bridge 1, GEM IWTP 5, port depth 8 */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x51, OMCI_ACT_CREATE, 47, 0x0101, c, 14, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "47 (GEM IWTP) Create -> result 0");
	expect(omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGEPORT, 0x0101, &idx) == OMCI_API_SUCCESS && idx == 0,
	       "47: bridge port mapped to index 0");
	expect(cap.total == 56, "47 Create: 56 ioctls (port add, 2 meter RMW, GEM interworking, tp, US info, flood + its 34 "
	       "well-known MC adds, tail)");
	expect(cap.ev[0].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET && ev_tbl(&cap, 0)->id == OMCID_GPE_TBL_BRIDGE_PORT &&
	       ev_tbl(&cap, 0)->index == 0 && ev_tbl(&cap, 0)->instance == 0x3f &&
	       gte_get(ev_tbl(&cap, 0), BP_VALID) == 1 && gte_get(ev_tbl(&cap, 0), BP_BRIDGE_INDEX) == 0,
	       "first: bridge_port_add writes a fresh valid row of bridge 0 (no read)");
	expect(cap.ev[1].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET && cap.ev[2].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET &&
	       cap.ev[3].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET && cap.ev[4].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET &&
	       ev_tbl(&cap, 2)->id == OMCID_GPE_TBL_BRIDGE_PORT && ev_tbl(&cap, 4)->id == OMCID_GPE_TBL_BRIDGE_PORT,
	       "then the ingress + egress meter disables (no traffic descriptor -> meter_delete RMW)");
	expect(ev_tbl(&cap, 5)->id == OMCID_GPE_TBL_DS_GEM_PORT && ev_tbl(&cap, 5)->index == 9 &&
	       ev_tbl(&cap, 5)->instance == 0, "then the DS GEM row of gpix 9 (COP table: instance 0)");
	expect(rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 9, DSG_VALID) == 1 &&
	       rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 9, DSG_INTERWORKING_OPT) == 6 &&
	       rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 9, DSG_MAX_BRIDGE_INDEX) == 0 &&
	       rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 9, 0, 0, 0x7fu) == 0,
	       "DS GEM row: interworking 6, valid, bridge_port_index0 = port 0");
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_TP_TYPE) == 3 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_TP_POINTER) == 9,
	       "bridge-port row: tp_type 3 (GEM), tp_pointer = gpix 9");
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE, 0, BR_FLOODING_EN) == 0x0010 && row_egress(&cap, 0, 4) == 0,
	       "bridge row: port 0 in the first non-UNI flooding slot (4)");
	expect(rowget(&cap, OMCID_GPE_TBL_LEARNING_LIMIT, 0, LL_LEARNING_LIMIT) == 8 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_LEARNING_EN) == 1,
	       "learning: limit = the PORT's depth 8, enabled (US GEM valid)");
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_LOCAL_SWITCHING) == 1 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_UUC_FLOOD_DIS) == 0 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_UMC_FLOOD_DIS) == 0 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_METER_INGRESS_EN) == 0,
	       "bridge-port row: local switching from the bridge (1), uuc/umc flood 0, meters off");
	{
		struct me *me = mib_me_find(&mib, 47, 0x0101);
		expect(me && get_be16(me->data) == 1 && me->data[3] == 5 && get_be16(me->data + 4) == 5 && me->data[23] == 8,
		       "47 MIB stored bridge ptr, tp type, tp ptr, depth");
	}

	/* 46 now counts the port */
	set_be16(c, 0x0800);
	expect(xfer(&ctx, &mib, 0x52, OMCI_ACT_GET, 46, 1, c, 2, rsp, &r) == 0 && r.content[3] == 1,
	       "46 port count = 1 with one bridge port");

	/* a 47 on a bridge that does not exist fails cleanly (stock: bridge_idx_get -1 -> -13) */
	mbpcd_content(c, 9, 5, 5, 0);
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x53, OMCI_ACT_CREATE, 47, 0x0102, c, 14, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_PROC_ERR && !mib_me_find(&mib, 47, 0x0102),
	       "47 on a missing bridge -> PROC_ERR, no instance");
	expect(cap.total == 0 && omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGEPORT, 0x0102, &idx) == OMCI_API_NOT_FOUND,
	       "... with no ioctl and no port mapped");

	/*@ Delete: the children first (79's preassign destroy: 5 ioctls, the misc group — stock2 ME 47 shutdown deletes
	 * 79/48/49/50 @0x41a692-0x41a6e8 before config_data_destroy @0x41a716), then 2 meter RMWs, the row cleared, the map
	 * released */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x54, OMCI_ACT_DELETE, 47, 0x0101, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "47 Delete -> result 0");
	expect(cap.total == 10 && cap.ev[9].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_VALID) == 0 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_TP_POINTER) == 0,
	       "47 Delete: 79's destroy (5) + 2 meter RMW + bridge_port_delete (row zeroed)");
	expect(omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGEPORT, 0x0101, &idx) == OMCI_API_NOT_FOUND &&
	       !mib_me_find(&mib, 47, 0x0101), "47 Delete released the port index and the ME");

	/*@ the 7.5.1 reserved port instance 0x081F -> bridge port 31 */
	mbpcd_content(c, 1, 5, 5, 0);
	expect(xfer(&ctx, &mib, 0x55, OMCI_ACT_CREATE, 47, 0x081F, c, 14, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGEPORT, 0x081F, &idx) == OMCI_API_SUCCESS && idx == 31,
	       "47 0x081F pinned to bridge port 31");
}

/* 45 learning on: the 7.5.1 per-port refresh re-applies each port's own learning depth after the bridge's */
static void t_bridge_refresh(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	mk_gem_pair(&ctx, &mib, &cap, 5, 0x0140, 9);
	msbp_content(c, 0, 0, 0, 0x10, 0);
	xfer(&ctx, &mib, 0x60, OMCI_ACT_CREATE, 45, 1, c, 17, rsp, &r);
	mbpcd_content(c, 1, 5, 5, 8);
	xfer(&ctx, &mib, 0x61, OMCI_ACT_CREATE, 47, 0x0101, c, 14, rsp, &r);
	expect(rowget(&cap, OMCID_GPE_TBL_LEARNING_LIMIT, 0, LL_LEARNING_LIMIT) == 0x3ff,
	       "learning off on the bridge: limit 0x3ff");
	/* Set 45 attr 2 learning_ind = 1 */
	set_be16(c, 0x4000); c[2] = 1;
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x62, OMCI_ACT_SET, 45, 1, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "45 Set learning on -> result 0");
	expect(rowget(&cap, OMCID_GPE_TBL_LEARNING_LIMIT, 0, LL_LEARNING_LIMIT) == 8,
	       "refresh: the port's own depth 8 overrides the bridge's 16 (7.5.1 refresh_mbp_mac_learning_depth)");
	expect(cap.total == 1 + 8 + 1 + 1 + 4, "45 Set: bridge_get, 4 per-port RMWs, aging, US info, learning RMW");
	/* the same Set with the port depth 0 -> no refresh for it: the bridge's 16 stays */
	{
		struct me *p = mib_me_find(&mib, 47, 0x0101), *b = mib_me_find(&mib, 45, 1);
		p->data[23] = 0;
		b->data[1] = 0;   /* stored learning_ind 0 again: a Set of the stored value is a no-op (stock2 Set core 0x429f3a) */
	}
	xfer(&ctx, &mib, 0x63, OMCI_ACT_SET, 45, 1, c, 3, rsp, &r);
	expect(rowget(&cap, OMCID_GPE_TBL_LEARNING_LIMIT, 0, LL_LEARNING_LIMIT) == 16,
	       "a port with depth 0 keeps the bridge's depth");
}

/*@ 130 mapper with two GEM IWTP pointers; validate; DSCP profile + OMCID-FIX(dscp profile ref); Delete */
static void t_bridge_130(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	u16 itp[8] = { 6, 7, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff };
	u32 idx = 99;

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	mk_gem_pair(&ctx, &mib, &cap, 6, 0x0141, 10);
	mk_gem_pair(&ctx, &mib, &cap, 7, 0x0142, 11);

	d1pm_content(c, 0xffff, itp, 1, 3, 0);   /* bridging mapping, default P-bit 3 */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x70, OMCI_ACT_CREATE, 130, 0x0201, c, 21, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "130 Create -> result 0");
	expect(omci_map_index_get(&ctx, OMCI_MAP_DOT1PMAPPER, 0x0201, &idx) == OMCI_API_SUCCESS && idx == 0,
	       "130: p-mapper row 0");
	expect(cap.total == 2 && cap.ev[0].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET &&
	       ev_tbl(&cap, 0)->id == OMCID_GPE_TBL_PMAPPER && cap.ev[1].cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET &&
	       ev_tbl(&cap, 1)->instance == 0x3f, "130 Create: the p-mapper row GET + SET only (no DSCP in P-bit mode)");
	expect(gte_get(ev_tbl(&cap, 1), PM_VALID) == 1 && gte_pm_itp_get(ev_tbl(&cap, 1), 0) == 10 &&
	       gte_pm_itp_get(ev_tbl(&cap, 1), 1) == 11 && gte_pm_itp_get(ev_tbl(&cap, 1), 2) == 0xff &&
	       gte_pm_itp_get(ev_tbl(&cap, 1), 7) == 0xff, "p-mapper row: itp 0/1 = gpix 10/11, unused = 0xff");
	expect(gte_get(ev_tbl(&cap, 1), PM_UNMARKED_OPT) == 1 && gte_get(ev_tbl(&cap, 1), PM_DEFAULT_PCP) == 3 &&
	       gte_get(ev_tbl(&cap, 1), PM_DSCP_TABLE_PTR) == 0, "p-mapper row: unmarked 1, default PCP 3, DSCP ptr 0");

	/* validate: tp_type 1 needs an existing PPTP UNI (none here), tp_type 0 needs tp_ptr 0xffff, unmarked {0,1} */
	d1pm_content(c, 0x0101, itp, 1, 0, 1);
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x71, OMCI_ACT_CREATE, 130, 0x0202, c, 21, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 1) == 0x8008 && !mib_me_find(&mib, 130, 0x0202),
	       "130 tp_type 1 -> no PPTP UNI 0x0101: PARAM_ERR, exec mask 0x8008, no instance");
	d1pm_content(c, 0x0005, itp, 1, 0, 0);
	expect(xfer(&ctx, &mib, 0x72, OMCI_ACT_CREATE, 130, 0x0202, c, 21, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 1) == 0x8008,
	       "130 tp_type 0 with tp_ptr != 0xffff -> PARAM_ERR 0x8008");
	d1pm_content(c, 0xffff, itp, 2, 0, 0);
	expect(xfer(&ctx, &mib, 0x73, OMCI_ACT_CREATE, 130, 0x0202, c, 21, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 1) == 0x0040,
	       "130 unmarked option 2 -> PARAM_ERR, attr 10 in the mask");
	expect(cap.total == 0, "130 validate failures issue no ioctl");
	set_be16(c, 0x0008); c[2] = 7;   /* Set attr 13 tp_type = 7 */
	expect(xfer(&ctx, &mib, 0x74, OMCI_ACT_SET, 130, 0x0201, c, 3, rsp, &r) == 0 &&
	       r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x0008 &&
	       mib_me_find(&mib, 130, 0x0201)->data[44] == 0, "130 Set tp_type 7 -> PARAM_ERR, exec 0x0008, not applied");

	/* DSCP mode: Set attr 10 = 0 + attr 11 map (DSCP 0 -> P-bit 5, DSCP 63 -> P-bit 7) */
	set_be16(c, 0x0060); c[2] = 0;
	memset(c + 3, 0, 24);
	c[3] = 0xA0;         /* bits 0-2 = 101 */
	c[3 + 23] = 0x07;    /* bits 189-191 = 111 */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x75, OMCI_ACT_SET, 130, 0x0201, c, 27, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "130 Set DSCP mode -> result 0");
	expect(cap.total == 128 + 2, "DSCP mode: 64 DSCP_DECODING RMWs + the p-mapper RMW");
	expect(ev_tbl(&cap, 0)->id == OMCID_GPE_TBL_DSCP_DECODING && ev_tbl(&cap, 0)->index == 0 &&
	       ev_tbl(&cap, 2)->index == 1, "DSCP rows (profile 0 << 6) | dscp, in order");
	expect(rowget(&cap, OMCID_GPE_TBL_DSCP_DECODING, 0, DSCP_PCP) == 5 &&
	       rowget(&cap, OMCID_GPE_TBL_DSCP_DECODING, 63, DSCP_PCP) == 7 &&
	       rowget(&cap, OMCID_GPE_TBL_DSCP_DECODING, 1, DSCP_PCP) == 0, "DSCP 0 -> 5, 63 -> 7, 1 -> 0");
	expect(rowget(&cap, OMCID_GPE_TBL_PMAPPER, 0, PM_UNMARKED_OPT) == 0 &&
	       rowget(&cap, OMCID_GPE_TBL_PMAPPER, 0, PM_DSCP_TABLE_PTR) == 0 && ctx.api.dscp[0].ref == 1,
	       "p-mapper row: DSCP mode, profile 0 (one reference)");
	/*@ OMCID-FIX(dscp profile ref): the same Set again keeps ONE reference (stock2 would hold 2 and leak one) */
	xfer(&ctx, &mib, 0x76, OMCI_ACT_SET, 130, 0x0201, c, 27, rsp, &r);
	expect(ctx.api.dscp[0].ref == 1 && ctx.api.pmapper_dscp_ref[0] == 1,
	       "OMCID-FIX(dscp profile ref): a repeated DSCP Set keeps one reference");
	/* a second mapper in P-bit mode, deleted: profile 0 keeps mapper 1's reference (stock2 would drop it) */
	d1pm_content(c, 0xffff, itp, 1, 0, 0);
	xfer(&ctx, &mib, 0x77, OMCI_ACT_CREATE, 130, 0x0203, c, 21, rsp, &r);
	xfer(&ctx, &mib, 0x78, OMCI_ACT_DELETE, 130, 0x0203, NULL, 0, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && ctx.api.dscp[0].ref == 1,
	       "OMCID-FIX(dscp profile ref): deleting a P-bit mapper leaves profile 0's reference");
	/* back to P-bit mode releases it */
	set_be16(c, 0x0040); c[2] = 1;
	xfer(&ctx, &mib, 0x79, OMCI_ACT_SET, 130, 0x0201, c, 3, rsp, &r);
	expect(ctx.api.dscp[0].ref == 0, "OMCID-FIX(dscp profile ref): back to P-bit mode releases the profile");

	/* Delete: the row cleared, the map released */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x7a, OMCI_ACT_DELETE, 130, 0x0201, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "130 Delete -> result 0");
	expect(cap.total == 3 && rowget(&cap, OMCID_GPE_TBL_PMAPPER, 0, PM_VALID) == 0 &&
	       omci_map_index_get(&ctx, OMCI_MAP_DOT1PMAPPER, 0x0201, &idx) == OMCI_API_NOT_FOUND,
	       "130 Delete: the row read (omci_api_pmapper_get @0x4366a2), then RMW to zero, map released");
}

/* 47 pointing at an 802.1p mapper (tp_type 3): the _pmapper leg, with and without a mapped Ethernet UNI */
static void t_bridge_47_pmapper(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	u16 itp[8] = { 6, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff, 0xffff };

	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	mk_gem_pair(&ctx, &mib, &cap, 6, 0x0141, 10);
	msbp_content(c, 0, 1, 0, 0, 0);
	xfer(&ctx, &mib, 0x80, OMCI_ACT_CREATE, 45, 1, c, 17, rsp, &r);
	d1pm_content(c, 0xffff, itp, 1, 0, 0);
	xfer(&ctx, &mib, 0x81, OMCI_ACT_CREATE, 130, 0x0201, c, 21, rsp, &r);

	/* no Ethernet UNI mapped (the UNI group is not implemented): stock's _pmapper returns before any table write */
	mbpcd_content(c, 1, 3, 0x0201, 0);
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x82, OMCI_ACT_CREATE, 47, 0x0102, c, 14, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "47 (p-mapper) Create -> result 0");
	expect(cap.total == 15 && rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_TP_TYPE) == 0,
	       "no UNI mapped: port add + 2 meter RMW + the 4 tail RMWs only, tp left 0 (stock2 0x43c536 early return)");
	expect(ctx.api.bridge[0].direction == 3, "p-mapper port: bridge direction 3");
	xfer(&ctx, &mib, 0x83, OMCI_ACT_DELETE, 47, 0x0102, NULL, 0, rsp, &r);

	/* with LAN port 0 mapped to a PPTP UNI (what the UNI group's ME 11 create will do) */
	expect(omci_map_explicit(&ctx, OMCI_MAP_PPTPETHUNI, 0x0101, 0) == OMCI_API_SUCCESS, "test: map UNI 0x0101 -> LAN 0");
	ctx.api.color_marking_us[0] = 2;
	ctx.api.color_marking_ds[0] = 4;
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x84, OMCI_ACT_CREATE, 47, 0x0102, c, 14, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "47 (p-mapper, UNI mapped) Create -> result 0");
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_TP_TYPE) == 2 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_TP_POINTER) == 0,
	       "bridge-port row: tp_type 2 (p-mapper), tp_pointer = p-mapper row 0");
	expect(rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 10, DSG_INTERWORKING_OPT) == 6 &&
	       rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 10, DSG_INGRESS_COLOR) == 3 &&
	       rowget(&cap, OMCID_GPE_TBL_US_GEM_PORT, 10, USG_QUEUE_MARKING) == 2,
	       "the mapper's GEM 10: interworking 6, DS ingress colour 3 (7.5.1), US queue marking = US colour 2");
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_INGRESS_COLOR) == 4,
	       "bridge-port ingress colour = DS colour 4");
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE, 0, BR_FLOODING_EN) & 0x0010u, "p-mapper port flooded (slot 4)");

	/* a 130 Set re-runs the p-mapper walker: the mapper's bridge port is re-wired */
	memset(fake_row(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, false)->data, 0, 32);
	set_be16(c, 0x0010); c[2] = 5;   /* attr 12 default P-bit */
	cap.n = cap.total = 0;
	expect(xfer(&ctx, &mib, 0x85, OMCI_ACT_SET, 130, 0x0201, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, 0, BP_TP_TYPE) == 2 &&
	       rowget(&cap, OMCID_GPE_TBL_PMAPPER, 0, PM_DEFAULT_PCP) == 5,
	       "130 Set: p-mapper row updated and the walker re-wired its bridge port (tp_type 2 again)");
}

/*@ The self-registering group registry (2026-10-13 refactor): every group is found, every class resolves, no class id is
 * registered twice, and the MIB's class array (what MIB-Upload walks) is sorted by class id and holds them all. */
static void t_registry(void)
{
	static const u16 want[] = { 2, 45, 46, 47, 130, 256, 257, 262, 266, 268, 272 };
	static struct mib m;
	u32 total = 0, dup = 0;
	expect(omcid_group_count() >= 3, "registry: >= 3 groups (base, datapath, bridge)");
	for (u32 i = 0; i < ARRAY_LEN(want); i++)
		expect(omci_me_class_find(want[i]) != NULL, "registry: an expected class resolves");
	expect(omci_me_class_find(0xffff) == NULL, "registry: an unknown class is NULL");
	for (u32 g = 0; g < omcid_group_count(); g++) {
		const struct omcid_group *gi = omcid_group_at(g);
		for (u32 i = 0; i < gi->nclasses; i++) {
			total++;
			for (u32 h = 0; h <= g; h++) {
				const struct omcid_group *gh = omcid_group_at(h);
				u32 lim = h == g ? i : gh->nclasses;
				for (u32 j = 0; j < lim; j++)
					if (gh->classes[j]->class_id == gi->classes[i]->class_id)
						dup++;
			}
		}
	}
	expect(dup == 0, "registry: no class id registered twice");
	expect(omcid_group_at(omcid_group_count()) == NULL, "registry: past the end is NULL");
	mib_init(&m);
	/*@ (framework 2026-10-13) the MIB also registers the model fallback of every class no group has: >= */
	expect(m.nclass >= total, "registry: the MIB registered every class");
	for (u32 g = 0; g < omcid_group_count(); g++)
		for (u32 i = 0; i < omcid_group_at(g)->nclasses; i++) {
			const struct me_class *k = omcid_group_at(g)->classes[i];
			/* ME 332 is gated by omci_psk; persona capabilities register only when stated — neither is active here. */
			expect(mib_class_lookup(&m, k->class_id) == ((k->persona_gated || k->class_id == OMCID_ME_ENHANCED_SEC_CTRL) ? NULL : k),
			       "registry: a group's class is the one the MIB registered (a persona capability: none, no persona)");
		}
	for (u32 i = 1; i < m.nclass; i++)
		expect(m.classes[i - 1].class_id < m.classes[i].class_id, "registry: MIB class array sorted by class id");
}

/* THE persona library the daemon ships, loaded by its own loader before any test (omcid_test.h) */ /*@ W1091 */
long omcid_test_lib_read(void *user, const char *path, char *buf, u32 cap)
{
	FILE *f;
	size_t n;
	(void)user;
	if (!(f = fopen(path, "rb")))
		return errno == ENOENT ? -ENOENT : -EIO;
	n = fread(buf, 1, cap, f);
	fclose(f);
	if (n >= cap)
		return -EFBIG;
	buf[n] = 0;
	return (long)n;
}

/*@ W1440 S1 (omcid_test.h): the synthetic library's text with synth_rows and synth_slot BY NAME ONLY (evidence provisional) */
static bool syn_flip_one(char *buf, size_t cap, const char *name)
{
	static const char EV[] = ",\"evidence\":\"model\"";
	char entry[64], *e, *next, *v;
	size_t len = strlen(buf), add = sizeof "provisional" - sizeof "model";
	snprintf(entry, sizeof entry, "{\"name\":\"%s\",", name);
	if (!(e = strstr(buf, entry)))
		return false;
	next = strstr(e + 1, "{\"name\":");   /* (the entry's own members only: the next device's object starts there) */
	v = strstr(e, EV);
	if (!v || (next && v > next) || len + add + 1u > cap)
		return false;
	v += sizeof EV - 1 - (sizeof "model\"" - 1);
	memmove(v + add, v, len + 1u - (size_t)(v - buf));
	memcpy(v, "provisional", sizeof "provisional" - 1);
	return true;
}

bool omcid_test_syn_by_name(char *buf, size_t cap)
{
	bool r = syn_flip_one(buf, cap, "synth_rows");
	return syn_flip_one(buf, cap, "synth_slot") && r;
}

const char *omcid_test_lib_file(void)
{
	const char *d = getenv("OMCID_TEST_LIBRARY");
	return d && *d ? d : "build/personas.json";
}

const char *omcid_test_lib_tmpl(void)
{
	const char *d = getenv("OMCID_TEST_TEMPLATES");
	return d && *d ? d : "src/presets/persona/";
}

static const struct omcid_library *g_test_lib;
const struct omcid_library *omcid_test_library(void) { return g_test_lib; }

u32 omcid_test_pol_words(const struct omcid_policy *pol)
{
	char w[16];
	u32 set = 0, k = 0;
	for (u32 r = 0; r < PP_SLOT_N; r++)   /* every slot's words but its first (the module's own answer), in order */
		for (u32 i = 1; profile_list_item(PROFILE_POLICY[r].words, i, w, sizeof w); i++, k++)
			if (pol->slot[r] == i)
				set |= 1u << k;
	for (u32 b = 0; b < PP_BEH_N; b++, k++)   /* then the behaviours */
		if (pol->behaviours >> b & 1u)
			set |= 1u << k;
	return set;
}

bool omcid_test_pol(const struct omcid_policy *pol, u8 uc, u8 ai, u8 gu, u8 tw, u32 beh)
{
	return pol->slot[OMCID_POL_UNKNOWN_CLASS] == uc && pol->slot[OMCID_POL_ABSENT_INSTANCE] == ai &&
	       pol->slot[OMCID_POL_GET_UNDEFINED] == gu && pol->slot[OMCID_POL_TABLE_WITH_OTHERS] == tw && pol->behaviours == beh;
}

static const struct omcid_cell *test_cell(const struct omcid_persona *p, const char *coord)
{
	unsigned cls = 0, inst = 0, attr = 0;
	return profile_cell_parse(coord, &cls, &inst, &attr) ? omcid_persona_cell(p, (u16)cls, (u16)inst, (u8)attr) : NULL;
}

int omcid_test_cnum(const struct omcid_persona *p, const char *coord)
{
	const struct omcid_cell *x = test_cell(p, coord);
	return x && x->state == OMCID_CELL_VALUE ? (int)omcid_cell_num(x) : -1;
}

const char *omcid_test_ctext(const struct omcid_persona *p, const char *coord)
{
	static char buf[4][4 * 25 + 1];
	static u32 at;
	const struct omcid_cell *x = test_cell(p, coord);
	char *o = buf[at++ % 4u];
	if (!x || x->state != OMCID_CELL_VALUE)
		return NULL;
	(void)omng_ident_render(x->bytes, x->len, o);
	return o;
}

int omcid_test_cev(const struct omcid_persona *p, const char *coord)
{
	const struct omcid_cell *x = test_cell(p, coord);
	return x ? (int)x->ev : -1;
}

/* THE LABEL DEVICES are labels.json's entries (gen_labels.py writes the file; lib_dist.py lower_label compiles each
 * into a model of its identity cells alone) — the file beside the templates' directory the tests read (omcid_test_lib_tmpl():
 * src/presets/persona/ -> src/presets/labels.json), read once. A device is a label device when its name is one of them (a local
 * profile never is). The file not read fails a check: every device would read as a model device */ /*@ W1334 part T29 */
bool omcid_test_label_device(const struct omcid_persona *d)
{
	static char names[16384];   /* "\n<name>\n<name>…\n" */
	static int state;           /* 0 not read yet, 1 read, -1 not read */
	char key[80];
	if (!state) {
		const char *t = omcid_test_lib_tmpl();
		size_t dl = strlen(t);
		char path[256], nm[48];
		char *buf = malloc(1u << 20);
		long n = -1;
		struct jv doc, devs, x;
		struct jit it;
		strbuf sb;
		while (dl && t[dl - 1] == '/')
			dl--;
		while (dl && t[dl - 1] != '/')
			dl--;   /* (the parent of persona/) */
		snprintf(path, sizeof path, "%.*slabels.json", (int)dl, t);
		state = -1;
		sb_init(&sb, names, sizeof names);
		sb_putc(&sb, '\n');
		if (buf && (n = omcid_test_lib_read(NULL, path, buf, 1u << 20)) > 0 && jv_strict(buf, (u32)n, 16, true, &doc) &&
		    jv_get(doc, "devices", &devs) && jit_start(devs, &it)) {
			state = 1;
			while (jit_next(&it, NULL, &x))
				if (jv_get_str(x, "name", nm, sizeof nm))
					sb_printf(&sb, "%s\n", nm);
				else
					state = -1;
			if (!sb_ok(&sb))
				state = -1;
		}
		free(buf);
		expect(state == 1, "library: the label devices' source (labels.json beside the templates) is read — which device is a "
		       "label device");
	}
	if (state != 1 || !d || d->local || d->kind != OMCID_PK_MODEL || !d->name)
		return false;
	snprintf(key, sizeof key, "\n%s\n", d->name);
	return strstr(names, key) != NULL;
}

/* the tests' device shorthand laid out as format 4 (tests/fmt4_shorthand.h) */ /*@ W1372 */
long omcid_test_fmt4(char *buf, u32 cap) { return t_fmt4(buf, cap); }

/* omcid_test_lib_load's reader: the text at TEST_LIB_MEM, every other path through the test's reader (or the disk) — each
 * text laid out as format 4 (omcid_test_fmt4) */
#define TEST_LIB_MEM "<test library text>"
static struct { const char *text; omcid_lib_read_fn rd; omcid_lib_list_fn ls; } g_tl;
static long tl_read(void *user, const char *path, char *buf, u32 cap)
{
	size_t n;
	long r;
	if (!g_tl.text || strcmp(path, TEST_LIB_MEM)) {
		r = g_tl.rd ? g_tl.rd(user, path, buf, cap) : omcid_test_lib_read(user, path, buf, cap);
		return r > 0 && strstr(path, ".json") ? omcid_test_fmt4(buf, cap) : r;
	}
	n = strlen(g_tl.text);
	if (n >= cap)
		return -EFBIG;
	memcpy(buf, g_tl.text, n + 1);
	return omcid_test_fmt4(buf, cap);
}
static long tl_list(void *user, const char *dir, char *names, u32 cap)
{
	return g_tl.ls(user, dir, names, cap);
}

const struct omcid_library *omcid_test_lib_load(const char *text, const char *local_dir, omcid_lib_read_fn rd,
						omcid_lib_list_fn ls)
{
	const struct omcid_library *l;
	g_tl.text = text;
	g_tl.rd = rd;
	g_tl.ls = ls;
	l = omcid_library_refresh(text ? TEST_LIB_MEM : omcid_test_lib_file(), omcid_test_lib_tmpl(), local_dir, tl_read,
				  ls ? tl_list : NULL, NULL);
	/*@ (the reader stays the view's until the next load: a local profile's rows are read through it again for the persona in
	 * force — W1334 part O6b, omcid_library.c rows_text) */
	g_tl.text = NULL;
	return l;
}

void omcid_test_lib_base(void)
{
	const struct omcid_library *l = omcid_test_lib_load(NULL, NULL, NULL, NULL);
	if (l != g_test_lib)
		expect(false, "library: the tests' library is the cached one again (its inputs unchanged)");
}

void omcid_test_lib_sweep(void)
{
	const struct omcid_library *live[1] = { g_test_lib };
	omcid_test_lib_base();
	omcid_library_keep(live, 1, NULL, 0);
}

u32 omcid_test_slot(const struct omcid_profile *p, u8 kind, bool prov)
{
	int l = omcid_prof_role(p, kind);
	return l < 0 ? OMCID_SLOTS : omcid_prof_slot((u32)l, prov ? OMCID_PEV_PROVISIONAL : OMCID_PEV_MODEL);
}

u8 omcid_test_why(const struct omcid_profile *p, u32 slot, u8 fact)
{
	return p && slot < OMCID_SLOTS && fact < OMCID_PF__N ? p->why[slot][fact] : 0;
}

/* the tests' profile in force (omcid_test.h) */ /*@ W1189 */
static const struct omcid_persona *g_test_dev, *g_test_stk;
static struct omcid_prof_opts g_test_own;
static void test_profile_set(void)
{
	struct omcid_profile p;
	omcid_profile_of(&p, g_test_dev, g_test_stk, false, &g_test_own);
	omcid_profile_set(&p);
}
void omcid_test_rows_set(int kind, const char *text)
{
	if (kind >= 0 && kind < 5)
		g_test_own.rows[kind] = text;
	test_profile_set();
}
void omcid_test_persona_set(const struct omcid_persona *d)
{
	g_test_dev = d;
	test_profile_set();
}
void omcid_test_stack_set(const struct omcid_persona *s)
{
	g_test_stk = s;
	test_profile_set();
}
void omcid_test_olt_row(struct mib *m, const char *vendor, const u8 *version)
{
	struct me *me = mib_me_find(m, 131, 0);
	if (!me)
		me = mib_me_create(m, 131, 0, NULL);
	if (!me)
		return;
	memcpy(me->data, vendor ? vendor : "    ", 4);
	if (version)
		memcpy(me->data + 24, version, 14);
}

void omcid_test_persona_render(const struct omcid_rb_ops *rb)
{
	static struct omcid_cfg c;
	static const struct omcid_opts o = { .omcc = 160 };
	omcid_cfg_resolve(&c, OMCID_OPT_P, NULL);   /* a start from the command line: nothing read */
	if (omcid_profile_get())
		c.prof = *omcid_profile_get();
	omcid_profile_render_ex(rb, &c, &o, omcid_test_cli_mib());   /* not_delivered reads the MIB */ /*@ W1297 */
}

bool omcid_test_cell_in_force(const char *doc, const char *id, const char *needle)
{
	char k[64];
	const char *r, *f, *e;
	snprintf(k, sizeof k, "{\"id\":\"%s\",", id);
	if (!doc || !(r = strstr(doc, k)) || !(f = strstr(r, "\"in_force\":{")) || !(e = strchr(f, '}')))
		return false;
	const char *n = strstr(f, needle);
	return n && n < e;   /* (the in_force half holds no object: its first '}' closes it) */
}

static void test_library_load(void)
{
	g_test_lib = omcid_library_refresh(omcid_test_lib_file(), omcid_test_lib_tmpl(), NULL, omcid_test_lib_read, NULL, NULL);
	expect(g_test_lib && g_test_lib->loaded, "library: the shipped persona library loads with THE loader (build/personas.json)");
	if (g_test_lib && !g_test_lib->loaded)
		SAY("  library: %s\n", g_test_lib->error);
	/*@ W1303: OMCID_TEST_PERSONA=<device> — that device's OEM table merged before any test, as the daemon's base would be (the
	 * memory measure: max RSS with no persona / each device on its own table, OMCID_TEST_ONLY naming no test; W1303 §9c) */
	{
		const char *pn = getenv("OMCID_TEST_PERSONA");
		if (pn && *pn) {
			const struct omcid_persona *d = omcid_persona_find(pn);
			u32 docs = 0, bytes = 0, n = omcid_library_tables_held(&docs, &bytes);
			expect(d != NULL, "library: OMCID_TEST_PERSONA names a device of the library whose OEM table (if any) loads");
			SAY("  library: OMCID_TEST_PERSONA %s: %s, %u merged cop%s, %u table document%s, %u bytes\n", pn,
			    d ? (d->oem_merged ? "its OEM table merged" : "names no OEM table") : "not loaded", (unsigned)n,
			    n == 1 ? "y" : "ies", (unsigned)docs, docs == 1 ? "" : "s", (unsigned)bytes);
		}
	}
}

extern const struct omcid_utest *const __start_omcid_utests[] __attribute__((weak));
extern const struct omcid_utest *const __stop_omcid_utests[] __attribute__((weak));

int main(void)
{
	/* OMCID_TEST_ONLY=<prefix>: only the self-registered tests whose name starts with it (a targeted make target, its mutants) */
	const char *only = getenv("OMCID_TEST_ONLY");
	test_library_load();   /* before any test (the personas are data the daemon reads at run time) */ /*@ W1091 */
	if (only && *only) {
		u32 nrun = 0;
		if (__start_omcid_utests)
			for (const struct omcid_utest *const *t = __start_omcid_utests; t < __stop_omcid_utests; t++)
				if (!strncmp((*t)->name, only, strlen(only))) {
					omcid_persona_mib_unbind();   /*@ (W1310: each test starts with no MIB built on a persona) */
					(*t)->fn();
					nrun++;
				}
		expect(nrun >= 1, "utest registry: OMCID_TEST_ONLY names at least one test");
		SAY("omcid_test: %d checks, %d failures (%u test(s) named %s*)\n", checks, fails, nrun, only);
		return fails ? 1 : 0;
	}
	t_registry();
	t_mic();
	t_mib_build();
	t_set_and_reset();
	t_get();
	t_errors();
	t_mib_upload();
	t_tcont_split();
	t_gemctp();
	t_gemiwtp();
	t_gal();
	t_mapper();
	t_bridge_45();
	t_bridge_47_gem();
	t_bridge_refresh();
	t_bridge_130();
	t_bridge_47_pmapper();
	/* every handler group's own test file (OMCID_UTEST), in link order; test/omcid_test_selfreg.c is the control */
	{
		u32 nreg = 0;
		if (__start_omcid_utests)
			for (const struct omcid_utest *const *t = __start_omcid_utests; t < __stop_omcid_utests; t++, nreg++) {
				omcid_persona_mib_unbind();   /*@ (W1310: each test starts with no MIB built on a persona) */
				(*t)->fn();
			}
		expect(nreg >= 1, "utest registry: the self-registered tests ran (>= the selfreg control)");
	}
	SAY("omcid_test: %d checks, %d failures\n", checks, fails);
	return fails ? 1 : 0;
}
