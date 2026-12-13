/* SPDX-License-Identifier: GPL-2.0-only */
/*@ trace_test.c — TEST ONLY: the OMCI recording (TASKS #486 P1). The recording is OUR omcid's log (src/common/omci_log.h, its
 * writer olog_put); the reader and decoder trace_dec.c's, #included here with a hook that plays a concurrent writer; the
 * export's redaction is omci_cred.h's. Host (ASan/UBSan) and MIPS (qemu). Every check has a name; the mutants (mutate_trace.py)
 * name the one they must fail. (W1352: the old hook library's version-2 ring — its writer, torn-slot and truncation groups —
 * went with its reader.)
 *   redact    the credential rule (omio.h omio_trace_secret_map), every row of DESIGN §2.2 (ME 256 attributes 3/10/11 in
 *             Get/Set/AVC/upload next, 65530/148/250/65296/65317/65323/65349 whole, MIB upload next of ME 256 and of ME 131, the
 *             fail-closed cases, the CRC; ZTE's 247/10; W813 the circuit pack's serial 6/3, R16; R17 the walk ==
 *             omio_secret_attr for every walked class and attribute; D38 the personal IP host / large string MEs 134, 157,
 *             347 untouched, R8b), readable classes untouched. The log KEEPS every message as sent (the canaries are in it);
 *             the export's MASKED form (omio_trace_redact, what omci_trace --mask prints — the view's SECRET flag below is
 *             its verdict) blanks exactly the marked bytes and holds no canary; the reader's marks equal it
 *   decode    names, results, the ME 171 row, the [secret] markers (text, JSON, raw) and the masked forms
 *   create    W996: a Create request's set-by-create body (a real OLT's 45 / 47 / 171 / 309 values, text / JSON / --assist),
 *             no body for an uncreatable class or a response, an extended Create cut inside its body, and the credential
 *             rule on a Create (ME 148 whole: shown + tagged, masked; the circuit pack 6: every value masked)
 *   log       TASKS #632 N2.6, format 3 (OUR omcid's log, src/common/omci_log.h): L1-L8 the writer and the snapshot protocol
 *             (both directions whole, time / origin, the before-image, enabled 0, 8 laps with pads, a writer releasing records
 *             during the copy and one lapping the whole log, the header checks); L9-L12 the reader: every record loads and
 *             renders (text, raw, pcap; JSON with its time and origin; a record's before-image slot, written by no producer
 *             since TASKS #672, is never read), --mask, an extended message whole and marked to its end, --since / --last /
 *             skipped;
 *             L13 a record whose size disagrees with its lengths stops the walk at it
 *   keep      TASKS #737 (W1157), the KEPT logs (src/common/omci_keep.h): K1-K17 — no pin before a MIB reset; the first pin
 *             with its 60-s pre-roll and omci.log's numbers; a reset inside a burst; QUIET / CAP / FULL / GAP; the latest pin;
 *             the refused log (whole bytes + answer, distinct, unanswered by eviction and by a TCI sent again, an injected
 *             answer ignored); a restarted omcid attaching; a file that cannot be made; the reader's kind words and --hex
 * rc 0 all pass, 1 a failure. */
#if !defined(__mips__)
#include <stdio.h>
#endif

#include "omci_cred.h"
static void lap_writer(void);
#define OLOG_AFTER_COPY() lap_writer()          /*@ TASKS #632 N2.6: a writer between the log's copy and the tpos re-read */
#include "../trace_dec.c"
#include "omci_keep.h"
#include "str/str.h"
#include <string.h>

#if defined(__mips__)
#define SAY(fmt, ...) dprintf(2, fmt, ##__VA_ARGS__)
#else
#define SAY(fmt, ...) fprintf(stderr, fmt, ##__VA_ARGS__)
#endif

static int fails, checks;
/* omcid's log (the recording) and the reader's work memory */
static u8 lg[OLOG_FILE_BYTES] __attribute__((aligned(8)));
static u8 lwork[OLOG_FILE_BYTES + 8u * (OLOG_FILE_BYTES / OLOG_REC_HDR + 1u) + 8u] __attribute__((aligned(8)));

static void expect(int cond, const char *name)
{
	checks++;
	if (!cond) {
		fails++;
		SAY("FAIL %s\n", name);
	}
}

/* a baseline message: tci, type, device 0x0A, class, instance, 32 content bytes (clen given, rest 0), then (with
 * trailer) 00 00 00 28 + a CRC stand-in 0xC1C2C3C4: 48 bytes like the event fifo delivers */
static u32 msg(u8 *m, u32 mt, u32 cls, u32 inst, const u8 *content, u32 clen, bool trailer)
{
	memset(m, 0, 48);
	m[0] = 0x80; m[1] = 0x01;
	m[2] = (u8)mt; m[3] = OMIO_DEV_BASE;
	m[4] = (u8)(cls >> 8); m[5] = (u8)cls; m[6] = (u8)(inst >> 8); m[7] = (u8)inst;
	if (clen > 32u) clen = 32u;
	if (content) memcpy(m + 8, content, clen);
	if (!trailer) return 40;
	m[43] = 0x28; m[44] = 0xC1; m[45] = 0xC2; m[46] = 0xC3; m[47] = 0xC4;
	return 48;
}

static bool zero(const u8 *p, u32 lo, u32 hi)
{
	for (u32 i = lo; i < hi; i++) if (p[i]) return false;
	return true;
}

static bool same(const u8 *a, const u8 *b, u32 lo, u32 hi)
{
	return memcmp(a + lo, b + lo, hi - lo) == 0;
}

static bool has(const void *hay, u32 n, const char *needle);

/* t_redact: record m in omcid's log, then return a view of its first 48 bytes in their MASKED form (omio_trace_redact on a
 * copy: what the logger's export shows) whose flags are the record's own plus OMIO_TRF_SECRET when the export's rule marked
 * something; the log
 * itself must hold the real bytes (R0: read back through the reader) and the masked form no canary (R11b) */
struct vrec { u32 len; u8 flags; u8 msg[OMIO_TRACE_MSG]; };
static struct vrec view;
static bool kept_real = true, masked_clean = true;
static u32 viewed;
static const struct vrec *putm(u32 dir, const u8 *m, u32 len)
{
	static struct trc_src s;
	static struct trc_info inf;
	static struct trc_rec r;
	u32 n = len < OMIO_TRACE_MSG ? len : OMIO_TRACE_MSG;
	u32 f = len >= 4u && m[3] == OMIO_DEV_EXT ? OLOG_F_EXT : 0u;   /* as omcid_sys_log.c flags an extended message */
	olog_put(lg, dir, f, dir ? 1u : 3u, 10u + viewed, 0, m, len, NULL, 0);
	kept_real = kept_real && trc_load(lg, sizeof lg, lwork, sizeof lwork, &s, &inf) == 0 && s.count == viewed + 1u;
	if (kept_real) {
		trc_get(&s, s.count - 1u, &r);
		kept_real = r.len == len && !memcmp(r.msg, m, n);
	}
	memset(&view, 0, sizeof view);
	view.len = len;
	memcpy(view.msg, m, n);
	view.flags = (u8)(r.flags | omio_trace_redact(view.msg, view.len));
	masked_clean = masked_clean && !has(view.msg, OMIO_TRACE_MSG, "CANARY");
	viewed++;
	return &view;
}

static bool has(const void *hay, u32 n, const char *needle)
{
	u32 k = strlen(needle);
	const u8 *h = hay;
	for (u32 i = 0; i + k <= n; i++) if (!memcmp(h + i, needle, k)) return true;
	return false;
}

/* ------------------------------------------------------------------------------------------------ redaction */
#define SERIAL "CANARYSN"                         /* 8 bytes: ONU-G attribute 3 */
#define LOGID  "CANARYLOGICALONUID000000"         /* 24: attribute 10 */
#define LPWD   "CANARYLPWD12"                     /* 12: attribute 11 */
#define SECRET "CANARYSECRETVALUE"

static void t_redact(void)
{
	u8 m[64], c[32];
	const struct vrec *r;

	olog_init(lg, sizeof lg, 0, 1);
	/* R1 ONU-G Get response, mask 0xE000: vendor id, version, serial number -> the serial blanked, the rest kept */
	c[0] = 0; c[1] = 0xE0; c[2] = 0x00;
	memcpy(c + 3, "HWTC", 4);
	memcpy(c + 7, "V1.2.3-VERSION", 14);
	memcpy(c + 21, SERIAL, 7);                       /* 25 value bytes: the serial's last byte does not fit */
	msg(m, OMIO_MT_AK | OMIO_ACT_GET, 256, 0, c, 28, true);
	r = putm(OMIO_DIR_UP, m, 48);
	expect((r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 29) && zero(r->msg, 29, 36) && same(r->msg, m, 36, 44) &&
	       zero(r->msg, 44, 48), "R1 [256 attr 3] Get response: serial number blanked; header, result, mask, vendor id, "
	       "version and the trailer kept; the CRC blanked");
	/* R2 ONU-G Get response, mask 0x0060: logical ONU ID + logical password */
	c[0] = 0; c[1] = 0x00; c[2] = 0x60;
	memcpy(c + 3, LOGID, 24);
	memcpy(c + 27, LPWD, 1);
	msg(m, OMIO_MT_AK | OMIO_ACT_GET, 256, 0, c, 28, true);
	r = putm(OMIO_DIR_UP, m, 48);
	expect((r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 11) && zero(r->msg, 11, 36),
	       "R2 [256 attrs 10, 11] Get response: logical ONU ID and password blanked");
	/* R3 ONU-G Set request, mask 0x0020 (attribute 11) */
	c[0] = 0x00; c[1] = 0x20;
	memcpy(c + 2, LPWD, 12);
	msg(m, OMIO_MT_AR | OMIO_ACT_SET, 256, 0, c, 14, true);
	r = putm(OMIO_DIR_DOWN, m, 48);
	expect((r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 10) && zero(r->msg, 10, 22) && zero(r->msg, 44, 48),
	       "R3 [256 attr 11] Set request: the password blanked, mask kept");
	/* R4 ONU-G Get response, mask 0xC000 (vendor + version): readable, not flagged */
	c[0] = 0; c[1] = 0xC0; c[2] = 0x00;
	memcpy(c + 3, "HWTC", 4);
	memcpy(c + 7, "V1.2.3-VERSION", 14);
	memset(c + 21, 0, 11);
	msg(m, OMIO_MT_AK | OMIO_ACT_GET, 256, 0, c, 32, true);
	r = putm(OMIO_DIR_UP, m, 48);
	expect(!(r->flags & OMIO_TRF_SECRET) && !memcmp(r->msg, m, 48),
	       "R4 [256 attrs 1, 2] Get response: vendor id and version stay readable, CRC kept, not flagged");
	/* R4b the same with bytes after the version (padding that is not zero): blanked, flagged */
	memcpy(c + 21, SECRET, 7);
	msg(m, OMIO_MT_AK | OMIO_ACT_GET, 256, 0, c, 32, true);
	r = putm(OMIO_DIR_UP, m, 48);
	expect((r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 29) && zero(r->msg, 29, 36),
	       "R4b [256] bytes past the declared attributes are blanked (flagged when not zero)");
	/* R5 ONU-G Get request (a mask, no values): untouched */
	c[0] = 0x20; c[1] = 0x60;
	msg(m, OMIO_MT_AR | OMIO_ACT_GET, 256, 0, c, 2, true);
	r = putm(OMIO_DIR_DOWN, m, 48);
	expect(r->flags == 0u && !memcmp(r->msg, m, 48), "R5 [256] Get request: no values, untouched");
	/* R5b ONU-G AVC of the operational state (attribute 8): readable */
	c[0] = 0x01; c[1] = 0x00; c[2] = 0x01;
	msg(m, 17, 256, 0, c, 3, true);
	r = putm(OMIO_DIR_UP, m, 48);
	expect(!(r->flags & OMIO_TRF_SECRET) && !memcmp(r->msg, m, 48), "R5b [256] AVC of attribute 8: readable");
	/* R5c ONU-G AVC of the logical password (attribute 11): blanked */
	c[0] = 0x00; c[1] = 0x20;
	memcpy(c + 2, LPWD, 12);
	msg(m, 17, 256, 0, c, 14, true);
	r = putm(OMIO_DIR_UP, m, 48);
	expect((r->flags & OMIO_TRF_SECRET) && zero(r->msg, 10, 22), "R5c [256 attr 11] AVC: blanked");

	/* R6 MIB upload next response carrying ME 256 with attributes 3 / 10 / 11 (header class 2, action 14) */
	c[0] = 0x01; c[1] = 0x00; c[2] = 0; c[3] = 0; c[4] = 0xE0; c[5] = 0x00;
	memcpy(c + 6, "HWTC", 4);
	memcpy(c + 10, "V1.2.3-VERSION", 14);
	memcpy(c + 24, SERIAL, 8);
	msg(m, OMIO_MT_AK | OMIO_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 32, true);
	r = putm(OMIO_DIR_UP, m, 48);
	expect((r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 32) && zero(r->msg, 32, 40) && zero(r->msg, 44, 48),
	       "R6 [upload next of 256, attr 3] the serial number blanked; the uploaded class, instance, mask, vendor id and "
	       "version kept");
	c[4] = 0x00; c[5] = 0x60;
	memcpy(c + 6, LOGID, 24);
	memcpy(c + 30, LPWD, 2);
	msg(m, OMIO_MT_AK | OMIO_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 32, true);
	r = putm(OMIO_DIR_UP, m, 48);
	expect((r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 14) && zero(r->msg, 14, 40),
	       "R6b [upload next of 256, attrs 10, 11] blanked");
	/* R7 MIB upload next response carrying ME 131 (OLT-G): readable */
	c[0] = 0x00; c[1] = 0x83; c[2] = 0; c[3] = 0; c[4] = 0xE0; c[5] = 0x00;
	memcpy(c + 6, "HWTC", 4);
	memcpy(c + 10, "MA5800-X7-EQUIPMEN", 18);
	memcpy(c + 28, "V800", 4);
	msg(m, OMIO_MT_AK | OMIO_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 32, true);
	r = putm(OMIO_DIR_UP, m, 48);
	expect(r->flags == 0u && !memcmp(r->msg, m, 48), "R7 [upload next of 131] OLT-G stays readable, untouched");

	/* R8 the whole-content classes: every value byte, whatever the mask */
	{
		/*@ (W681, #526: + ZTE's 250 PPPoE settings, 65296 PPPoE test — Nokia's ONT generic V2 on a Nokia OLT, masked whole on
		 * every OLT — and 65317 IPoE test; W1439: + FiberHome's 65323 PPPoE user names and passwords, whole on every OLT, and
		 * its 65349, strings of unknown content) */
		static const u16 whole[] = { 65530, 148, 250, 65296, 65317, 65323, 65349 };
		for (u32 i = 0; i < ARRAY_LEN(whole); i++) {
			char name[96];
			strbuf nb;
			bool ok;
			c[0] = 0x80; c[1] = 0x00;
			memcpy(c + 2, SECRET, 17);
			msg(m, OMIO_MT_AR | OMIO_ACT_SET, whole[i], 1, c, 19, true);
			r = putm(OMIO_DIR_DOWN, m, 48);
			ok = (r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 10) && zero(r->msg, 10, 40) && zero(r->msg, 44, 48);
			c[0] = 0; c[1] = 0x80; c[2] = 0x00;
			memcpy(c + 3, SECRET, 17);
			msg(m, OMIO_MT_AK | OMIO_ACT_GET, whole[i], 1, c, 20, true);
			r = putm(OMIO_DIR_UP, m, 48);
			ok = ok && (r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 11) && zero(r->msg, 11, 36);
			memcpy(c, SECRET, 17);
			msg(m, OMIO_MT_AR | OMIO_ACT_CREATE, whole[i], 1, c, 17, true);
			r = putm(OMIO_DIR_DOWN, m, 48);
			ok = ok && (r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 8) && zero(r->msg, 8, 40);
			/* the same ME uploaded */
			c[0] = (u8)(whole[i] >> 8); c[1] = (u8)whole[i]; c[2] = 0; c[3] = 1; c[4] = 0x01; c[5] = 0x00;
			memcpy(c + 6, SECRET, 17);
			msg(m, OMIO_MT_AK | OMIO_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 23, true);
			r = putm(OMIO_DIR_UP, m, 48);
			ok = ok && (r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 14) && zero(r->msg, 14, 40);
			sb_init(&nb, name, sizeof name);
			sb_printf(&nb, "R8 [%u] Set / Get response / Create / upload next: every value byte blanked", whole[i]);
			expect(ok, name);
		}
	}
	/* R8b the IP host MEs (134 IPv4, 347 IPv6: a MAC, addresses, the ONT identifier) and the large string (157)
	 * are PERSONAL, not credentials: the export's credential rule leaves them alone (a no-consent report masks them by the
	 * data-class table instead — pon_watch ME_STRUCT, mib.uc DIAG) */ /*@ D38, W815 */
	{
		static const u16 personal[] = { 134, 157, 347 };
		bool ok = true;
		for (u32 i = 0; i < ARRAY_LEN(personal); i++) {
			c[0] = 0x80; c[1] = 0x00;
			memcpy(c + 2, "PERSONALHOSTNAME1", 17);
			msg(m, OMIO_MT_AR | OMIO_ACT_SET, personal[i], 1, c, 19, true);
			r = putm(OMIO_DIR_DOWN, m, 48);
			ok = ok && r->flags == 0u && !memcmp(r->msg, m, 48);
			c[0] = (u8)(personal[i] >> 8); c[1] = (u8)personal[i]; c[2] = 0; c[3] = 1; c[4] = 0x01; c[5] = 0x00;
			memcpy(c + 6, "PERSONALHOSTNAME1", 17);
			msg(m, OMIO_MT_AK | OMIO_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 23, true);
			r = putm(OMIO_DIR_UP, m, 48);
			ok = ok && r->flags == 0u && !memcmp(r->msg, m, 48);
		}
		expect(ok, "R8b [134, 157, 347] Set / upload next: personal, not a credential — untouched by the export's rule (D38)");
	}
	/*@ R15 (W681, #526 Z12-03) ZTE's ONT3-G (ME 247): attribute 10, the ONU password the OLT provisions, blanked — walked with
	 * ZTE's own sizes (1,1,14,4,1,4,4,4,4,10,…); attribute 3 (the ONU type = the equipment id) stays readable */
	{
		bool ok;
		c[0] = 0x20; c[1] = 0x40;                           /* Set: attribute 3 (14 bytes) + attribute 10 (10 bytes) */
		memcpy(c + 2, "ZXHNF601V6.0\0\0", 14);
		memcpy(c + 16, "CANARYPW10", 10);
		msg(m, OMIO_MT_AR | OMIO_ACT_SET, 247, 0, c, 26, true);
		r = putm(OMIO_DIR_DOWN, m, 48);
		ok = (r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 24) && zero(r->msg, 24, 34) && zero(r->msg, 44, 48);
		c[0] = 0x00; c[1] = 0x40;                           /* Set of attribute 10 alone */
		memcpy(c + 2, "CANARYPW10", 10);
		msg(m, OMIO_MT_AR | OMIO_ACT_SET, 247, 0, c, 12, true);
		r = putm(OMIO_DIR_DOWN, m, 48);
		ok = ok && (r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 10) && zero(r->msg, 10, 20);
		expect(ok, "R15 [247 attr 10] Set: ZTE's ONU password blanked, attribute 3 and the mask kept");
		c[0] = 0; c[1] = 0x20; c[2] = 0x00;                 /*@ Wacke's Get: attribute 3 only */
		memcpy(c + 3, "ZXHNF601V6.0\0\0", 14);
		memset(c + 17, 0, 15);
		msg(m, OMIO_MT_AK | OMIO_ACT_GET, 247, 0, c, 32, true);
		r = putm(OMIO_DIR_UP, m, 48);
		expect(!(r->flags & OMIO_TRF_SECRET) && !memcmp(r->msg, m, 48),
		       "R15b [247 attr 3] Get response: the ONU type stays readable, untouched");
	}
	/* R16 the circuit pack (ME 6): attribute 3, the serial number, is the GTC serial number omcid answers ONU-G 3
	 * with — blanked in a Get response and a MIB upload next; walked with the circuit pack's own sizes (1, 1, 8, 14, 4, 1, 1,
	 * 1, 20,...), so its type, ports, version, vendor id, operational state and equipment id stay readable */ /*@ W813, D12 */
	{
		bool ok;
		c[0] = 0; c[1] = 0xF0; c[2] = 0x00;                 /* Get response, attrs 1-4: type, ports, serial, version */
		c[3] = 0xF9; c[4] = 1;
		memcpy(c + 5, SERIAL, 8);
		memcpy(c + 13, "V1.2.3-CPACK00", 14);
		msg(m, OMIO_MT_AK | OMIO_ACT_GET, 6, 0x0180, c, 27, true);
		r = putm(OMIO_DIR_UP, m, 48);
		expect((r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 13) && zero(r->msg, 13, 21) && same(r->msg, m, 21, 35) &&
		       zero(r->msg, 44, 48), "R16 [6 attr 3] Get response: the circuit pack's serial blanked; type, ports, version kept");
		c[0] = 0x00; c[1] = 0x06; c[2] = 0x01; c[3] = 0x80; c[4] = 0xF0; c[5] = 0x00;   /* upload next of 6/0x0180 */
		c[6] = 0xF9; c[7] = 1;
		memcpy(c + 8, SERIAL, 8);
		memcpy(c + 16, "V1.2.3-CPACK00", 14);
		msg(m, OMIO_MT_AK | OMIO_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 30, true);
		r = putm(OMIO_DIR_UP, m, 48);
		ok = (r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 16) && zero(r->msg, 16, 24) && same(r->msg, m, 24, 38);
		expect(ok, "R16b [upload next of 6, attr 3] the serial blanked; the uploaded class, instance, mask, type, ports and "
		       "version kept");
		c[0] = 0; c[1] = 0x08; c[2] = 0x80;                 /* Get response, attrs 5 + 9: vendor id, equipment id */
		memcpy(c + 3, "HWTC", 4);
		memcpy(c + 7, "READABLE-EQUIPMENT-I", 20);
		msg(m, OMIO_MT_AK | OMIO_ACT_GET, 6, 0xff01, c, 27, true);
		r = putm(OMIO_DIR_UP, m, 48);
		expect(!(r->flags & OMIO_TRF_SECRET) && !memcmp(r->msg, m, 48),
		       "R16c [6 attrs 5, 9] Get response: vendor id and equipment id stay readable, untouched");
		c[0] = 0x02; c[1] = 0x00; c[2] = 0x01;               /* AVC of attribute 7 (operational state) */
		msg(m, 17, 6, 0x0180, c, 3, true);
		r = putm(OMIO_DIR_UP, m, 48);
		expect(!(r->flags & OMIO_TRF_SECRET) && !memcmp(r->msg, m, 48), "R16d [6] AVC of attribute 7: readable");
	}
	/* R17 THE WALK AGREES WITH THE PER-ATTRIBUTE RULE: for every walked class and every attribute it knows that fits a
	 * baseline Get response (25 value bytes), a Get response, a Set request and a MIB upload next carrying that attribute
	 * alone, its value all 0xA5: the value bytes are marked exactly when omio_secret_attr says so (the rule mib.uc and
	 * pon_watch are held to) — a rule the walk does not apply fails here (the sizes come from the walk's own table: a wrong
	 * SIZE is R1 / R15 / R16's to see) */ /*@ W813 */
	{
		static const u16 walked[] = { 256, 247, 6 };
		char bad[160];
		bool ok = true;
		u32 tried = 0;
		bad[0] = 0;
		for (u32 w = 0; w < ARRAY_LEN(walked); w++) {
			u32 sec, known;
			const u8 *size = omio_tr_layout(walked[w], &sec, &known);
			for (u32 a = 1; size && a <= 16u; a++) {
				u32 sz = (known >> (16u - a)) & 1u ? size[a - 1u] : 0u, want = omio_secret_attr(walked[w], a);
				u16 bit = (u16)(0x8000u >> (a - 1u));
				for (u32 kind = 0; sz && sz <= 25u && kind < 3u; kind++) {
					u8 map[OMIO_TRACE_MSG];
					u32 v0, got = 1;
					memset(c, 0, sizeof c);
					if (kind == 0) {                        /* Get response: result, mask, values */
						c[1] = (u8)(bit >> 8); c[2] = (u8)bit;
						memset(c + 3, 0xA5, sz);
						msg(m, OMIO_MT_AK | OMIO_ACT_GET, walked[w], 1, c, 3 + sz, true);
						v0 = 11;
					} else if (kind == 1) {                 /* Set request: mask, values */
						c[0] = (u8)(bit >> 8); c[1] = (u8)bit;
						memset(c + 2, 0xA5, sz);
						msg(m, OMIO_MT_AR | OMIO_ACT_SET, walked[w], 1, c, 2 + sz, true);
						v0 = 10;
					} else {                                /* MIB upload next: class, instance, mask, values */
						c[0] = (u8)(walked[w] >> 8); c[1] = (u8)walked[w]; c[3] = 1;
						c[4] = (u8)(bit >> 8); c[5] = (u8)bit;
						memset(c + 6, 0xA5, sz);
						msg(m, OMIO_MT_AK | OMIO_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 6 + sz, true);
						v0 = 14;
					}
					memset(map, 0, sizeof map);
					(void)omio_trace_secret_map(m, 48, map);
					for (u32 i = v0; i < v0 + sz && i < 40u; i++)
						got = got && (want ? map[i] : !map[i]);
					tried++;
					if (!got) {
						ok = false;
						if (!bad[0]) {
							strbuf nb;
							sb_init(&nb, bad, sizeof bad);
							sb_printf(&nb, " - first: class %u attribute %u kind %u (rule: %s)", walked[w], a, kind,
								     want ? "secret" : "readable");
						}
					}
				}
			}
		}
		{
			char name[320];
			strbuf nb;
			sb_init(&nb, name, sizeof name);
			sb_printf(&nb, "R17 the rule's walk marks exactly the attributes omio_secret_attr names (256, 247, 6: %u messages)%s",
				     tried, bad);
			expect(ok && tried > 60u, name);
		}
	}
	/* R9 readable classes: ONU2-G, software image, OLT-G, a service ME */
	{
		static const u16 readable[] = { 257, 7, 131, 171, 84 };
		bool ok = true;
		for (u32 i = 0; i < ARRAY_LEN(readable); i++) {
			c[0] = 0; c[1] = 0x80; c[2] = 0x00;
			memcpy(c + 3, "READABLE-EQUIPMENT-ID", 20);
			msg(m, OMIO_MT_AK | OMIO_ACT_GET, readable[i], 0, c, 23, true);
			r = putm(OMIO_DIR_UP, m, 48);
			ok = ok && r->flags == 0u && !memcmp(r->msg, m, 48);
		}
		expect(ok, "R9 [257, 7, 131, 171, 84] Get responses stay readable, untouched");
	}
	/* R10 fail closed: a value-carrying type this redaction does not parse (Get current data response) on a sensitive
	 * class; an extended ONU-G Get response with the serial; an extended one without; an extended upload next; a
	 * foreign device id */
	c[0] = 0;
	memcpy(c + 1, SECRET, 17);
	msg(m, OMIO_MT_AK | 28u, 148, 1, c, 18, true);
	r = putm(OMIO_DIR_UP, m, 48);
	expect((r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 8) && zero(r->msg, 8, 40),
	       "R10 fail closed: an unparsed type on a sensitive class loses every content byte");
	{
		u8 e[64];
		memset(e, 0, sizeof e);
		e[2] = OMIO_MT_AK | OMIO_ACT_GET; e[3] = OMIO_DEV_EXT; e[4] = 0x01; e[5] = 0x00; e[9] = 30;
		e[10] = 0; e[11] = 0xE0; e[12] = 0;
		memcpy(e + 13, "HWTC", 4);
		memcpy(e + 17, "V1.2.3-VERSION", 14);
		memcpy(e + 31, SERIAL, 8);
		r = putm(OMIO_DIR_UP, e, 44);
		expect((r->flags & (OMIO_TRF_SECRET | OMIO_TRF_EXT)) == (OMIO_TRF_SECRET | OMIO_TRF_EXT) &&
		       same(r->msg, e, 0, 13) && zero(r->msg, 13, 48),
		       "R10b extended ONU-G Get response with attribute 3: every value blanked (layout not walked), flagged extended");
		e[11] = 0xC0;                                   /* vendor + version only, but bytes follow them */
		r = putm(OMIO_DIR_UP, e, 44);
		expect((r->flags & OMIO_TRF_SECRET) && same(r->msg, e, 0, 13) && zero(r->msg, 13, 48),
		       "R10c extended ONU-G Get response without 3/10/11: still every value blanked (the layout is not walked)");
		memset(e + 10, 0, 38);
		e[2] = OMIO_MT_AK | OMIO_ACT_MIB_UPLOAD_NEXT; e[4] = 0; e[5] = 2;
		e[10] = 0; e[11] = 20; e[12] = 0x00; e[13] = 0x83; e[16] = 0x80; e[17] = 0;
		memcpy(e + 18, "HWTC", 4);
		r = putm(OMIO_DIR_UP, e, 48);
		expect((r->flags & OMIO_TRF_SECRET) && same(r->msg, e, 0, 18) && zero(r->msg, 18, 48),
		       "R10d extended MIB upload next: everything after the first entry's header blanked");
		msg(m, OMIO_MT_AR | OMIO_ACT_SET, 171, 1, (const u8 *)SECRET, 17, true);
		m[3] = 0x0C;
		r = putm(OMIO_DIR_DOWN, m, 48);
		expect((r->flags & OMIO_TRF_SECRET) && same(r->msg, m, 0, 8) && zero(r->msg, 8, 48),
		       "R10e a device id other than 0x0A/0x0B: everything after the 8-byte header blanked");
	}
	/* the log keeps the real bytes, the masked form loses every canary */ /*@ TASKS #521 / D38 */
	expect(kept_real && viewed >= 30u, "R0 every message of the rule's table is recorded with its REAL bytes (nothing blanked)");
	{
		bool kept = has(lg, sizeof lg, SERIAL) && has(lg, sizeof lg, LOGID) && has(lg, sizeof lg, LPWD) &&
			    has(lg, sizeof lg, SECRET);
		expect(kept, "R11 the credentials are IN the log, in clear");
	}
	expect(masked_clean, "R11b no canary byte string in any message's masked form (what leaves the unit)");
	/* R13: the reader's marks (trc_prepare: the rule) equal the export's verdict (omio_trace_redact) over the first 48 bytes,
	 * and masking by them (trc_mask) gives exactly its bytes there, for every record of this table */
	{
		static struct trc_src s;
		static struct trc_info inf;
		static struct trc_rec x;
		u32 bad = 0, n = 0;
		if (trc_load(lg, sizeof lg, lwork, sizeof lwork, &s, &inf) == 0) n = s.count;
		for (u32 i = 0; i < n; i++) {
			u8 b[48];
			trc_get(&s, i, &x);
			memcpy(b, x.msg, 48);
			u32 f = omio_trace_redact(b, x.len);
			bool tail = false;                       /* a mark past byte 48 (an extended message) */
			for (u32 k = 48; k < x.n; k++) tail = tail || x.smap[k];
			if ((x.flags & OMIO_TRF_SECRET) || (!x.secret != !f && !(tail && !f))) bad++;
			trc_mask(&x);
			if (memcmp(x.msg, b, 48) || !x.masked) bad++;
		}
		expect(n == viewed && n >= 30u && bad == 0u,
		       "R13 the reader's marks = the export's rule, and its masking = omio_trace_redact, record by record");
	}
}

/* ------------------------------------------------------------------------------------------------ decode */
static void t_decode(void)
{
	static char b[4096];
	strbuf sb;
	struct trc_rec r;
	u8 c[32];
	u32 n;

	expect(str_eq(trc_type_name(14), "MIB upload next") && str_eq(trc_type_name(29), "Set table") &&
	       trc_type_name(3) == NULL, "names: message types");
	expect(str_eq(trc_result_name(4), "unknown ME") && str_eq(trc_result_name(9), "attribute(s) failed or unknown") &&
	       trc_result_name(8) == NULL, "names: results");
	expect(str_eq(trc_class_name(171), "Extended VLAN tagging operation configuration data") &&
	       str_eq(trc_class_name(257), "ONU2-G") && str_eq(trc_class_name(65530), "CTC LOID authentication (vendor-specific)") &&
	       trc_class_name(9999) == NULL, "names: classes (sorted table)");
	{
		bool sorted = true;
		for (u32 i = 1; i < ARRAY_LEN(class_names); i++) sorted = sorted && class_names[i - 1].cls < class_names[i].cls;
		expect(sorted, "names: the class table is strictly sorted (the binary search needs it)");
	}
	/* a ME 171 Set of attribute 6: untagged frames get VID 100 */
	memset(&r, 0, sizeof r);
	r.n = OMIO_TRACE_MSG;                             /* (a baseline message's 48 bytes, as the reader holds it) */
	r.seq = 7; r.clock_s = 99; r.len = 48; r.dir = 0;
	c[0] = 0x04; c[1] = 0x00;
	memcpy(c + 2, "\xf8\x00\x00\x00\xf8\x00\x00\x00\x00\x0f\x80\x00\x00\x00\x03\x24", 16);
	msg(r.msg, OMIO_MT_AR | OMIO_ACT_SET, 171, 0x0101, c, 18, true);
	sb_init(&sb, b, sizeof b);
	trc_json(&sb, &r);
	expect(sb_ok(&sb) && has(b, sb.len, "\"treat_inner\":{\"prio\":0,\"vid\":100,\"tpid_dei\":4}") &&
	       has(b, sb.len, "\"filter_outer\":{\"prio\":15,\"vid\":4096,\"tpid_dei\":0}") &&
	       has(b, sb.len, "\"default\":\"default rule for untagged frames\""), "decode: ME 171 row fields (json)");
	sb_init(&sb, b, sizeof b);
	trc_text(&sb, &r);
	expect(has(b, sb.len, "attr 6 Received frame VLAN tagging operation table = f8000000f8000000000f800000000324") &&
	       has(b, sb.len, "inner prio 0 vid 100 tpid/dei 4"), "decode: ME 171 row fields (text)");
	/* an ONU-G Get response with the serial: shown and marked; masked: gone, still marked */ /*@ TASKS #521 */
	c[0] = 0; c[1] = 0xA0; c[2] = 0;
	memcpy(c + 3, "HWTC", 4);
	memcpy(c + 7, "CANARYSN", 8);
	msg(r.msg, OMIO_MT_AK | OMIO_ACT_GET, 256, 0, c, 15, true);
	trc_prepare(&r);
	sb_init(&sb, b, sizeof b);
	trc_text(&sb, &r);
	expect(r.secret && has(b, sb.len, "attr 1 Vendor id = \"HWTC\"\n") &&
	       has(b, sb.len, "attr 3 Serial number = 43414e415259534e [secret]\n") && has(b, sb.len, "result 0 (success)") &&
	       has(b, sb.len, " [secret]\n      attr 1"), "decode: ONU-G Get response — the serial SHOWN, its line and the header "
	       "end with [secret], the vendor id's does not");
	{
		/* the text marker contract: every line holding a canary byte string ends with the tag */
		bool ok = true;
		u32 ls = 0;
		for (u32 i = 0; i < sb.len; i++) {
			if (b[i] != '\n') continue;
			if (has(b + ls, i - ls, "43414e41")) ok = ok && i - ls >= 9u && !memcmp(b + i - 9, " [secret]", 9);
			ls = i + 1;
		}
		expect(ok, "decode: text — every line holding a credential ends with \" [secret]\"");
	}
	sb_init(&sb, b, sizeof b);
	trc_json(&sb, &r);
	expect(has(b, sb.len, "\"index\":3,\"name\":\"Serial number\",\"raw\":\"43414e415259534e\",\"secret\":true,"
		   "\"value\":\"43414e415259534e\"") &&
	       has(b, sb.len, "\"index\":1,\"name\":\"Vendor id\",\"raw\":\"48575443\",\"secret\":false") &&
	       has(b, sb.len, "\"secret\":true,\"masked\":false") &&
	       has(b, sb.len, "\"secret_mask\":\"" "000000000000000000000000000000"                  /* header, result, mask, vendor */
		   "ffffffffffffffff" "ffffffffffffffffffffffffff"                                     /* serial, padding to 36 */
		   "0000000000000000" "ffffffff\""),                                                  /* masks + trailer, CRC */
	       "decode: ONU-G json — the serial's raw + value kept, attribute and record secret, secret_mask = serial, padding, CRC");
	sb_init(&sb, b, sizeof b);
	trc_raw(&sb, &r);
	expect(has(b, sb.len, "43414e415259534e") && sb.len > 10u && !memcmp(b + sb.len - 10, " [secret]\n", 10),
	       "decode: raw — the real hex, the line ends with [secret]");
	trc_mask(&r);
	sb_init(&sb, b, sizeof b);
	trc_text(&sb, &r);
	expect(!has(b, sb.len, "43414e41") && has(b, sb.len, "attr 3 Serial number = [masked] [secret]\n") &&
	       has(b, sb.len, "attr 1 Vendor id = \"HWTC\"\n") && has(b, sb.len, " [masked] [secret]\n      attr 1"),
	       "decode: masked text — the serial reads [masked], the vendor id stays, the tags stay");
	sb_init(&sb, b, sizeof b);
	trc_json(&sb, &r);
	expect(!has(b, sb.len, "CANARY") && !has(b, sb.len, "43414e41") &&
	       has(b, sb.len, "\"index\":3,\"name\":\"Serial number\",\"raw\":null,\"secret\":true,\"value\":null") &&
	       has(b, sb.len, "\"secret\":true,\"masked\":true"), "decode: masked json — raw and value null, the hex blanked");
	sb_init(&sb, b, sizeof b);
	trc_raw(&sb, &r);
	expect(!has(b, sb.len, "43414e41") && !memcmp(b + sb.len - 10, " [secret]\n", 10), "decode: masked raw — hex blanked, tag kept");
	r.flags = 0;
	trc_prepare(&r);
	/*@ K40 §3: an answer held back (not sent) — the one held kind since the notification rules went with the rules engine */
	r.flags = OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL;
	trc_prepare(&r);
	sb_init(&sb, b, sizeof b);
	trc_text(&sb, &r);
	expect(has(b, sb.len, "[not sent: the answer to a message the OLT did not send]"), "decode: an injected answer is marked not sent (text)");
	sb_init(&sb, b, sizeof b);
	trc_json(&sb, &r);
	expect(has(b, sb.len, "\"sent\":false,\"injected_answer\":true"), "decode: an injected answer (json)");
	/* an unknown-attribute mask bit ends the decode with a note */
	c[0] = 0; c[1] = 0x00; c[2] = 0x02;                   /* ME 2 attribute 15 */
	msg(r.msg, OMIO_MT_AK | OMIO_ACT_GET, 2, 0, c, 3, true);
	r.flags = 0;
	trc_prepare(&r);
	sb_init(&sb, b, sizeof b);
	trc_text(&sb, &r);
	expect(has(b, sb.len, "attr 15: attribute layout not known to this decoder"), "decode: an unknown attribute is named, not guessed");
	/* pcap record: header, MACs by direction, ethertype, payload */
	{
		static u8 p[TRC_PCAP_REC_MAX];
		u8 h[TRC_PCAP_HDR];
		trc_pcap_header(h);
		r.dir = 1;
		r.len = 60;
		trc_pcap_rec(p, &r);
		expect(get_be32(h) == 0xa1b2c3d4u && get_be32(h + 20) == 1u && get_be32(p + 8) == 62u && get_be32(p + 12) == 74u &&
		       !memcmp(p + 16, "\x02\x00\x00OLT", 6) && !memcmp(p + 22, "\x02\x00\x00ONU", 6) && p[28] == 0x88 &&
		       p[29] == 0xB5 && !memcmp(p + 30, r.msg, 48), "pcap: header, upstream MACs, ethertype 0x88B5, orig_len of a "
		       "truncated message");
	}
	n = 0;
	(void)n;
}

/*@ ------------------------------------------------------------------------------------------------ log (format 3)
 * TASKS #632 N2.6: OUR omcid's log (src/common/omci_log.h) — the writer, the snapshot protocol, and the reader */
static u8 lbuf[OLOG_FILE_BYTES] __attribute__((aligned(8)));
static u32 lap_records;                  /* OLOG_AFTER_COPY: records the "writer" adds between the copy and the tpos re-read */
static u32 lap_size;

/* a message whose bytes say which record it is: seq in bytes 0..3 of the content, then a pattern up to len */
static void pat(u8 *m, u32 seq, u32 len)
{
	for (u32 i = 0; i < len; i++) m[i] = (u8)(seq * 7u + i);
	if (len >= 12u) { m[8] = (u8)(seq >> 24); m[9] = (u8)(seq >> 16); m[10] = (u8)(seq >> 8); m[11] = (u8)seq; }
}

static bool pat_ok(const u8 *m, u32 seq, u32 len)
{
	static u8 e[OLOG_MSG_MAX];
	pat(e, seq, len);
	return !memcmp(m, e, len);
}

/* the size of record seq in the wrap test: mostly baseline, every 7th extended (300..1900 bytes) */
static u32 wsize(u32 seq)
{
	return seq % 7u == 0u ? 300u + (seq * 131u) % 1600u : (seq & 1u) ? 44u : 48u;
}

static void lap_writer(void)
{
	static u8 m[OLOG_MSG_MAX];
	u32 k = lap_records;
	lap_records = 0;
	while (k--) {
		u32 seq = ((struct olog_hdr *)(void *)lg)->head + 1u, len = lap_size ? lap_size : wsize(seq);
		pat(m, seq, len);
		olog_put(lg, seq & 1u, 0, OLOG_O_UNKNOWN, seq, 0, m, len, NULL, 0);
	}
}

static u32 walk_all(const struct olog_view *v, u32 *first, u32 *last, bool *content_ok, int *end)
{
	struct olog_entry e;
	u32 cur = 0, n = 0, prev = 0;
	int k;
	*content_ok = true;
	*first = *last = 0;
	while ((k = olog_next(v, &cur, &e)) > 0) {
		if (!n) *first = e.seq;
		if (prev && e.seq != prev + 1u) *content_ok = false;
		if (e.len != wsize(e.seq) || !pat_ok(e.msg, e.seq, e.len) || e.dir != (e.seq & 1u) || e.sec != e.seq) *content_ok = false;
		prev = *last = e.seq;
		n++;
	}
	*end = k;
	return n;
}

/* render one record of a loaded source as text / json / raw / pcap into four buffers */
struct four { char t[8192], j[16384], r[8192]; u8 p[TRC_PCAP_REC_MAX]; u32 tl, jl, rl, pl; };
static void render(const struct trc_src *s, u32 i, bool mask, struct four *f)
{
	static struct trc_rec r;
	strbuf sb;
	trc_get(s, i, &r);
	if (mask) trc_mask(&r);
	sb_init(&sb, f->t, sizeof f->t); trc_text(&sb, &r); f->tl = sb.len;
	sb_init(&sb, f->j, sizeof f->j); trc_json(&sb, &r); f->jl = sb.len;
	sb_init(&sb, f->r, sizeof f->r); trc_raw(&sb, &r); f->rl = sb.len;
	f->pl = trc_pcap_rec(f->p, &r);
}

/* a Create request's body — the set-by-create attributes in attribute order (G.988: no mask). The fixture
 * VALUES are a real OLT's Creates as a third-party ONU stack logged them, field by field (external_repos/Anime4000_RTL960x
 * Firmware/V2801F/files/omci_log.log lines 497, 499, 501, 505: MacBriServProf / MacBriPortCfgData / ExtVlanTagOperCfgData /
 * McastOperProf Create of 0x0101 — DATA); the bytes are those values laid out in that log's field order, which is the order and
 * the sizes of trc_sbc_table (the log names every field of 45, 47 a1-a9 + a13, 171 a1 + a7 and 309 a1-a6, a10-a13, a16) */ /*@ W996 (W991 G13) */
static void t_create(void)
{
	static char b[8192];
	strbuf sb;
	struct trc_rec r;
	u32 na, sm;
	/* ME 45: span 0, learning 0, port bridging 0, priority 0x8000, max age 0x1400, hello 0x0200, fwd delay 0x0f00, unknown MAC
	 * discard 0, learning depth 0, aging time 0 */
	static const u8 c45[] = { 0, 0, 0, 0x80, 0x00, 0x14, 0x00, 0x02, 0x00, 0x0f, 0x00, 0, 0, 0, 0, 0, 0 };
	/* ME 47: bridge 0x0101, port 1, TP type 1, TP 0x0101, priority 0, path cost 1, span 0, encap 0, LAN FCS 0, learning depth 0 */
	static const u8 c47[] = { 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x01, 0, 0, 0, 0 };
	static const u8 c171[] = { 0x02, 0x01, 0x01 };                   /* association type 2 (PPTP), ME 0x0101 */
	/* ME 309: v3, function 0, immediate leave 1, US TCI 0, tag control 0, rate 16, robustness 2, querier 0, query interval 30,
	 * max response 100, DS TCI 000000 */
	static const u8 c309[] = { 3, 0, 1, 0, 0, 0, 0, 0, 0, 0x10, 2, 0, 0, 0, 0, 0, 0, 0, 0x1e, 0, 0, 0, 0x64, 0, 0, 0 };
	_Static_assert(sizeof c309 == 26, "ME 309's set-by-create body is 26 bytes");

	expect(trc_sbc_table(45, &na, &sm) && sm == 0xffc0 && na == 10 && trc_sbc_table(47, &na, &sm) && sm == 0xff88 &&
	       trc_sbc_table(171, &na, &sm) && sm == 0x8200 && trc_sbc_table(309, &na, &sm) && sm == 0xfc79 &&
	       trc_sbc_table(268, &na, &sm) && sm == 0xfac0 && !trc_sbc_table(256, &na, &sm) && na == 0 && sm == 0 &&
	       !trc_sbc_table(350, &na, &sm), "create: the set-by-create masks of 45 / 47 / 171 / 309 / 268 are omcid's; ONU-G and "
	       "an unknown class have none");
	{       /* the table is sorted and every set-by-create attribute has a size and a name */
		bool ok = true;
		for (u32 i = 0; i < ARRAY_LEN(trc_sbc_tab); i++) {
			ok = ok && (!i || trc_sbc_tab[i - 1].cls < trc_sbc_tab[i].cls) && trc_sbc_tab[i].mask;
			for (u32 a = 0; a < trc_sbc_tab[i].n; a++)
				ok = ok && (!(trc_sbc_tab[i].mask & (0x8000u >> a)) == !trc_sbc_tab[i].a[a].size) &&
				     (!trc_sbc_tab[i].a[a].size || trc_sbc_tab[i].a[a].name);
		}
		expect(ok, "create: trc_sbc_tab sorted, each set-by-create attribute sized and named, the others size 0");
	}
	memset(&r, 0, sizeof r);
	r.n = OMIO_TRACE_MSG;                             /* (a baseline message's 48 bytes, as the reader holds it) */
	r.seq = 499; r.clock_s = 12; r.len = 48; r.dir = 0;
	msg(r.msg, OMIO_MT_AR | OMIO_ACT_CREATE, 45, 0x0101, c45, sizeof c45, true);
	trc_prepare(&r);
	sb_init(&sb, b, sizeof b);
	trc_text(&sb, &r);
	expect(!r.secret && has(b, sb.len, "Create request class 45 (MAC bridge service profile) inst 0x0101\n") &&
	       has(b, sb.len, "      attr 1 Spanning tree ind = 0\n      attr 2 Learning ind = 0\n      attr 3 Port bridging ind = 0\n"
		   "      attr 4 Priority = 32768\n      attr 5 Max age = 5120\n      attr 6 Hello time = 512\n"
		   "      attr 7 Forward delay = 3840\n      attr 8 Unknown MAC addr discard = 0\n      attr 9 MAC learning depth = 0\n"
		   "      attr 10 MAC aging time = 0\n") && !has(b, sb.len, "mask 0x"),
	       "create: ME 45 (a real OLT's values) — all ten set-by-create attributes in order, no mask in the header");
	msg(r.msg, OMIO_MT_AR | OMIO_ACT_CREATE, 47, 0x0101, c47, sizeof c47, true);
	trc_prepare(&r);
	sb_init(&sb, b, sizeof b);
	trc_text(&sb, &r);
	expect(has(b, sb.len, "      attr 1 Bridge id pointer = 0x0101\n      attr 2 Port num = 1\n      attr 3 TP type = 1\n"
		   "      attr 4 TP pointer = 0x0101\n      attr 5 Port priority = 0\n      attr 6 Port path cost = 1\n"
		   "      attr 7 Port spanning tree ind = 0\n      attr 8 Encapsulation method = 0\n      attr 9 LAN FCS ind = 0\n"
		   "      attr 13 MAC learning depth = 0\n") && !has(b, sb.len, "attr 10") && !has(b, sb.len, "attr 11"),
	       "create: ME 47 — attributes 1-9 and 13 (10-12 are not set-by-create), the Set decoder's names and formats");
	sb_init(&sb, b, sizeof b);
	trc_json(&sb, &r);
	expect(has(b, sb.len, "\"mask\":null,\"attrs\":[{\"index\":1,\"name\":\"Bridge id pointer\",\"raw\":\"0101\",\"secret\":false,"
		   "\"value\":257},") && has(b, sb.len, "{\"index\":13,\"name\":\"MAC learning depth\",\"raw\":\"00\""),
	       "create: ME 47 json — attrs in order with raw + value, mask null");
	sb_init(&sb, b, sizeof b);
	expect(trc_assist_rec(&sb, &r, false) && has(b, sb.len, "\"attrs\":{\"1\":257,\"2\":1,\"3\":1,\"4\":257,"),
	       "create: ME 47 --assist — the attrs the assistant reads (attribute 3 TP type)");
	msg(r.msg, OMIO_MT_AR | OMIO_ACT_CREATE, 171, 0x0101, c171, sizeof c171, true);
	trc_prepare(&r);
	sb_init(&sb, b, sizeof b);
	trc_text(&sb, &r);
	expect(has(b, sb.len, "inst 0x0101\n      attr 1 Association type = 2\n      attr 7 Associated ME pointer = 0x0101\n") &&
	       !has(b, sb.len, "attr 2 "), "create: ME 171 — attribute 1 then 7, packed (G.988: no gap for 2-6)");
	sb_init(&sb, b, sizeof b);
	expect(trc_assist_rec(&sb, &r, false) && has(b, sb.len, "\"attrs\":{\"1\":2,\"7\":257}"),
	       "create: ME 171 --assist — attrs 1 and 7 (the assistant's VEIP / UNI-type findings read them)");
	msg(r.msg, OMIO_MT_AR | OMIO_ACT_CREATE, 309, 0x0101, c309, sizeof c309, true);
	trc_prepare(&r);
	sb_init(&sb, b, sizeof b);
	trc_text(&sb, &r);
	expect(has(b, sb.len, "      attr 1 IGMP version = 3\n      attr 2 IGMP function = 0\n      attr 3 Immediate leave = 1\n"
		   "      attr 4 Upstream IGMP TCI = 0000\n      attr 5 Upstream IGMP tag control = 0\n      attr 6 Upstream IGMP rate = 16\n"
		   "      attr 10 Robustness = 2\n      attr 11 Querier IP address = 00000000\n      attr 12 Query interval = 30\n"
		   "      attr 13 Query max response time = 100\n      attr 16 Downstream IGMP and multicast TCI = 000000\n"),
	       "create: ME 309 — the eleven set-by-create attributes (1-6, 10-13, 16) at their sizes, 26 bytes");
	/*@ a class OUR omcid does not let the OLT create: header only, as before W996 */
	msg(r.msg, OMIO_MT_AR | OMIO_ACT_CREATE, 350, 0x0001, c45, sizeof c45, true);
	trc_prepare(&r);
	sb_init(&sb, b, sizeof b);
	trc_text(&sb, &r);
	expect(!has(b, sb.len, "attr "), "create: a class without a set-by-create layout prints no attribute line");
	/* a Create RESPONSE carries no body: no attribute line */
	msg(r.msg, OMIO_MT_AK | OMIO_ACT_CREATE, 47, 0x0101, (const u8 *)"\x00\x00\x00", 3, true);
	r.dir = 1;
	trc_prepare(&r);
	sb_init(&sb, b, sizeof b);
	trc_text(&sb, &r);
	expect(has(b, sb.len, "result 0 (success)") && !has(b, sb.len, "attr "), "create: a Create response prints no body");
	r.dir = 0;
	/* an extended Create whose content ends inside the body: the attributes that fit, then the stop line */
	msg(r.msg, OMIO_MT_AR | OMIO_ACT_CREATE, 171, 0x0101, NULL, 0, false);
	r.msg[3] = OMIO_DEV_EXT; r.msg[8] = 0; r.msg[9] = 2; r.msg[10] = 0x0a; r.msg[11] = 0x01;
	r.len = 16; r.flags = OMIO_TRF_EXT;
	trc_prepare(&r);
	sb_init(&sb, b, sizeof b);
	trc_text(&sb, &r);
	expect(has(b, sb.len, "      attr 1 Association type = 10\n      attr 7 Associated ME pointer: value cut at the end of the "
		   "value bytes\n"), "create: an extended Create cut inside its body — the attributes that fit, then why it stopped");
	r.flags = 0; r.len = 48;

	/* THE CREDENTIAL RULE ON A CREATE (omci_cred.h: a Create of a credential class marks EVERY value byte, no mask to walk):
	 * ME 148 (authentication security method, creatable: attribute 1) — its value is shown in the ring's own view and tagged;
	 * --mask blanks it and prints [masked]; no canary in the masked text, JSON or raw */
	{
		u8 c[32];
		memset(c, 0, sizeof c);
		c[0] = 0x5a;                                     /* validation scheme: the canary byte */
		memcpy(c + 1, "CANARYPW", 8);                    /* bytes past the body: marked too (fail closed) */
		msg(r.msg, OMIO_MT_AR | OMIO_ACT_CREATE, 148, 0x0001, c, sizeof c, true);
		trc_prepare(&r);
		sb_init(&sb, b, sizeof b);
		trc_text(&sb, &r);
		expect(r.secret && has(b, sb.len, " [secret]\n      attr 1 Validation scheme = 90 [secret]\n"),
		       "create: ME 148 — a credential class's Create is SECRET; its body line shows the value and ends with [secret]");
		trc_mask(&r);
		sb_init(&sb, b, sizeof b);
		trc_text(&sb, &r);
		expect(has(b, sb.len, " [masked] [secret]\n      attr 1 Validation scheme = [masked] [secret]\n") &&
		       !has(b, sb.len, "= 90") && zero(r.msg, 8, 40), "create: ME 148 masked — [masked], the content blanked");
		sb_init(&sb, b, sizeof b);
		trc_json(&sb, &r);
		expect(has(b, sb.len, "{\"index\":1,\"name\":\"Validation scheme\",\"raw\":null,\"secret\":true,\"value\":null}") &&
		       !has(b, sb.len, "43414e41") && !has(b, sb.len, "\"raw\":\"5a\""), "create: ME 148 masked json — raw / value null");
		sb_init(&sb, b, sizeof b);
		trc_raw(&sb, &r);
		expect(!has(b, sb.len, "43414e41") && !has(b, sb.len, "5a43"), "create: ME 148 masked raw — no canary");
		/* the circuit pack (6) is a WALKED class: a Create has no mask to walk, so every value byte is marked (fail closed) */
		memset(c, 0, sizeof c);
		c[0] = 0x2f; c[1] = 0x01; c[2] = 0x07;
		msg(r.msg, OMIO_MT_AR | OMIO_ACT_CREATE, 6, 0x0101, c, 3, true);
		r.flags = 0;
		trc_prepare(&r);
		trc_mask(&r);
		sb_init(&sb, b, sizeof b);
		trc_text(&sb, &r);
		expect(has(b, sb.len, "      attr 1 Type = [masked] [secret]\n      attr 6 Administrative state = [masked] [secret]\n"
			   "      attr 10 Card configuration = [masked] [secret]\n"),
		       "create: ME 6 (walked) masked — every set-by-create value [masked] (no mask to walk: fail closed)");
	}
}

static void t_log(void)
{
	static u8 m[OLOG_MSG_MAX], b4[48];
	static struct four B;
	struct olog_view v;
	struct olog_entry e;
	struct trc_src s3;
	struct trc_info i3;
	struct olog_hdr *h = (struct olog_hdr *)(void *)lg;
	u32 cur, n, first, last, seq;
	bool ok;
	int end;

	/* L1 a new log */
	olog_init(lg, sizeof lg, 77, 1);
	expect(olog_check(lg, sizeof lg) == 0 && h->head == 0u && h->tseq == 1u && h->wpos == 0u && h->tpos == 0u &&
	       h->data_size == OLOG_FILE_BYTES - OLOG_HDR_BYTES && h->created_s == 77u && h->enabled == 1u,
	       "L1 log: a new log is valid and empty (head 0, tseq 1)");
	/* L2 records both ways, whole, with their time and origin; L3 a record written with a before-image carries it */
	msg(m, OMIO_MT_AR | OMIO_ACT_SET, 171, 0x0101, (const u8 *)"\x04\x00", 2, true);
	seq = olog_put(lg, OMIO_DIR_DOWN, 0, 3, 100, 250, m, 48, NULL, 0);
	msg(b4, OMIO_MT_AK | OMIO_ACT_GET, 256, 0, (const u8 *)"\x00\x20\x00" "V1", 5, false);
	memcpy(m, b4, 44);
	m[11] = 'X';
	(void)olog_put(lg, OMIO_DIR_UP, 0, 3, 100, 263, m, 44, b4, 44);
	pat(m, 3, 300);
	m[3] = OMIO_DEV_EXT;
	(void)olog_put(lg, OMIO_DIR_DOWN, OMIO_TRF_EXT, 3, 101, 0, m, 300, NULL, 0);
	expect(olog_snapshot(lg, sizeof lg, lbuf, sizeof lbuf, &v) == 0 && seq == 1u && v.head == 3u, "L2 log: three records written");
	cur = 0;
	ok = olog_next(&v, &cur, &e) == 1 && e.seq == 1u && e.dir == OMIO_DIR_DOWN && e.len == 48u && e.sec == 100u && e.ms == 250u &&
	     e.origin == 3u && e.blen == 0u && !e.before;
	ok = ok && olog_next(&v, &cur, &e) == 1 && e.seq == 2u && e.dir == OMIO_DIR_UP && e.len == 44u && e.blen == 44u &&
	     e.flags == 0u && e.msg[11] == 'X' && e.before && !memcmp(e.before, b4, 44) && e.ms == 263u;
	expect(ok, "L2/L3 log: whole messages in order with dir, time, origin; a before-image is carried");
	ok = olog_next(&v, &cur, &e) == 1 && e.seq == 3u && e.len == 300u && (e.flags & OMIO_TRF_EXT) && pat_ok(e.msg, 3, 3) &&
	     !memcmp(e.msg + 4, m + 4, 296) && olog_next(&v, &cur, &e) == 0;
	expect(ok, "L2 log: an extended message of 300 bytes is kept whole");
	/* L4 recording off */
	h->enabled = 0;
	expect(olog_put(lg, 0, 0, 0, 1, 0, m, 48, NULL, 0) == 0u && h->head == 3u, "L4 log: enabled 0 writes nothing");
	h->enabled = 1;

	/* L5 wrap-around: ~8 laps of mixed sizes (pads at the ring's end, implicit and written) */
	olog_init(lg, sizeof lg, 0, 1);
	for (seq = 1; seq <= 20000u; seq++) {
		u32 len = wsize(seq);
		pat(m, seq, len);
		olog_put(lg, seq & 1u, 0, 0, seq, 0, m, len, NULL, 0);
	}
	expect(olog_snapshot(lg, sizeof lg, lbuf, sizeof lbuf, &v) == 0, "L5 log: snapshot after the laps");
	n = walk_all(&v, &first, &last, &ok, &end);
	expect(end == 0 && ok && last == 20000u && first == h->tseq && n == last - first + 1u && (u32)(h->wpos - h->tpos) <= h->data_size &&
	       n > 500u, "L5 log: after laps the newest records are whole and consecutive, the first is tseq, the walk ends cleanly");
	/* L13 a record whose size disagrees with its lengths (a torn or foreign header): the walk stops AT it — a reader never
	 * takes a wrong record boundary (the size is shortened by 4, so every other header check still passes) */
	{
		struct olog_rec rr;
		u32 k = 0, off = 0, want = 0;
		bool torn = false;
		cur = 0;
		while (olog_next(&v, &cur, &e) == 1) {
			k++;
			if (k > 10u && e.len + e.blen >= 16u) {
				off = (u32)(e.msg - v.buf) - OLOG_REC_HDR;
				want = k - 1u;
				torn = true;
				break;
			}
		}
		if (torn) {
			memcpy(&rr, lbuf + off, sizeof rr);
			rr.size = (u16)(rr.size - 4u);
			memcpy(lbuf + off, &rr, sizeof rr);
		}
		n = walk_all(&v, &first, &last, &ok, &end);
		expect(torn && end == -1 && n == want && ok, "L13 log: the walk stops at a record whose size disagrees with its lengths");
	}
	/* L6 a writer releasing records during the copy: they drop out of the view, the rest holds */
	lap_records = 40;
	lap_size = 0;
	expect(olog_snapshot(lg, sizeof lg, lbuf, sizeof lbuf, &v) == 0, "L6 log: snapshot with a writer during the copy");
	n = walk_all(&v, &first, &last, &ok, &end);
	expect(end == 0 && ok && last == 20000u && first > v.tseq && n == last - first + 1u && first == h->tseq,
	       "L6 log: records the writer released during the copy are left out; every record left is whole and in order");
	/* L7 a writer lapping the whole log during the copy: nothing holds */
	lap_records = 4u * (OLOG_FILE_BYTES / 48u);
	lap_size = 48;
	expect(olog_snapshot(lg, sizeof lg, lbuf, sizeof lbuf, &v) == 0 && v.len == 0u, "L7 log: lapped during the copy: an empty view");
	lap_size = 0;
	/* L8 the header checks */
	h->magic ^= 1u;
	expect(olog_check(lg, sizeof lg) == -2, "L8 log: a bad magic is refused");
	h->magic ^= 1u;
	h->version = 2;
	expect(olog_check(lg, sizeof lg) == -3, "L8 log: another version is refused");
	h->version = OLOG_VERSION;
	h->tpos = h->wpos - h->data_size - 4u;
	expect(olog_check(lg, sizeof lg) == -4, "L8 log: positions that do not hold are refused");
	h->tpos = h->wpos;
	h->data_size = 100;
	expect(olog_check(lg, sizeof lg) == -4, "L8 log: a ring below its minimum is refused");

	/*@ L9 the reader: every record loads, renders (text, raw, pcap) and its JSON carries its time and origin — never a
	 * before-image slot (TASKS #672: no producer writes one; W1353: not read); L10 --mask leaves no credential */
	{
		static const struct { u32 dir, mt, cls, inst, flags; const char *c; u32 clen; bool bi; } S[] = {
			{ 0, OMIO_MT_AR | OMIO_ACT_SET, 171, 0x0101, 0, "\x04\x00\xf8\x00\x00\x00\xf8\x00\x00\x00\x00\x0f\x80\x00\x00\x00\x03\x24", 18, false },
			{ 1, OMIO_MT_AK | OMIO_ACT_SET, 171, 0x0101, 0, "\x00", 1, false },
			{ 0, OMIO_MT_AR | OMIO_ACT_GET, 256, 0, 0, "\xb0\x00", 2, false },
			{ 1, OMIO_MT_AK | OMIO_ACT_GET, 256, 0, 0, "\x00\xb0\x00HWTCCANARY1VVVVVVVVVVVVVV", 25, false },
			{ 1, OMIO_MT_AK | OMIO_ACT_GET, 7, 0, 0, "\x00\x40\x00" "V8R017C00S1", 14, true },   /* + a before-image slot */
			{ 1, OMIO_MT_AK | OMIO_ACT_CREATE, 47, 1, OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL, "\x00", 1, false },
			{ 0, OMIO_MT_AR | OMIO_ACT_SET, 148, 1, 0, "\x80\x00PASSWORD", 10, false },
		};
		u32 k, bad = 0, badm = 0;
		olog_init(lg, sizeof lg, 5, 1);
		for (k = 0; k < ARRAY_LEN(S); k++) {
			u32 len = msg(m, S[k].mt, S[k].cls, S[k].inst, (const u8 *)S[k].c, S[k].clen, S[k].dir == 0) ;
			if (S[k].dir) { m[40] = 0; m[41] = 0; m[42] = 0; m[43] = 0x28; len = 44; }
			memcpy(b4, m, 44);
			b4[20] ^= 0x55;                          /* the before-image slot: another byte, never read */
			olog_put(lg, S[k].dir, S[k].flags, 3, 200u + k, 0, m, len, S[k].bi ? b4 : NULL, 44);
		}
		expect(trc_load(lg, sizeof lg, lwork, sizeof lwork, &s3, &i3) == 0 && s3.count == ARRAY_LEN(S) &&
		       i3.head == ARRAY_LEN(S) && i3.held == ARRAY_LEN(S) && s3.skipped == 0u,
		       "L9 reader: the log loads, with every record, head and held");
		for (int msk = 0; msk < 2; msk++)
			for (k = 0; k < ARRAY_LEN(S); k++) {
				render(&s3, k, msk, &B);
				if (!B.tl || !B.rl || B.pl < 30u || !has(B.j, B.jl, ",\"mono_ms\":") || !has(B.j, B.jl, ",\"origin\":\"olt\"") ||
				    has(B.j, B.jl, "before") || has(B.t, B.tl, "before"))
					bad++;
				if (msk && (has(B.t, B.tl, "CANARY") || has(B.j, B.jl, "CANARY") || has(B.r, B.rl, "43414e415259") ||
					    has(B.t, B.tl, "PASSWORD") || has(B.j, B.jl, "50415353")))
					badm++;
			}
		expect(bad == 0u, "L9 reader: every record renders (text, raw, pcap; JSON with its mono_ms and origin; a before-image "
		       "slot not read)");
		expect(badm == 0u, "L10 reader: --mask on format 3 leaves no credential in text, JSON or raw");
	}
	/* L10b a before-image slot holding a credential is never printed (the reader does not read the slot) */
	{
		static struct trc_rec r;
		static char t[8192];
		strbuf sb;
		olog_init(lg, sizeof lg, 5, 1);
		msg(b4, OMIO_MT_AK | OMIO_ACT_GET, 256, 0, (const u8 *)"\x00\x20\x00" "CANARYSN", 11, false);
		memcpy(m, b4, 44);
		memset(m + 11, 0, 8);
		olog_put(lg, 1, 0, 3, 9, 0, m, 44, b4, 44);
		expect(trc_load(lg, sizeof lg, lwork, sizeof lwork, &s3, &i3) == 0 && s3.count == 1u, "L10b reader: loaded");
		trc_get(&s3, 0, &r);
		sb_init(&sb, t, sizeof t);
		trc_text(&sb, &r);
		expect(!has(t, sb.len, "43414e41") && !has(t, sb.len, "CANARY") && !has(t, sb.len, "before"),
		       "L10b reader: a before-image slot is not read — its credential is never printed");
	}
	/* L11 an extended message longer than 48 bytes: whole, no truncation note; a credential class marked to the end */
	{
		static struct trc_rec r;
		static char t[8192];
		strbuf sb;
		olog_init(lg, sizeof lg, 5, 1);
		memset(m, 0, 100);
		m[0] = 0x80; m[1] = 2; m[2] = OMIO_MT_AR | OMIO_ACT_SET; m[3] = OMIO_DEV_EXT; m[4] = 1; m[5] = 0;
		m[8] = 0; m[9] = 90;
		memcpy(m + 12, "CANARYSN", 8);
		memcpy(m + 90, "CANARYTAIL", 10);
		olog_put(lg, 0, OMIO_TRF_EXT, 3, 9, 0, m, 100, NULL, 0);
		expect(trc_load(lg, sizeof lg, lwork, sizeof lwork, &s3, &i3) == 0, "L11 reader: loaded");
		trc_get(&s3, 0, &r);
		ok = r.n == 100u && r.secret && r.smap[12] && r.smap[99] && !r.smap[11];
		sb_init(&sb, t, sizeof t);
		trc_text(&sb, &r);
		ok = ok && has(t, sb.len, "[extended]") && !has(t, sb.len, "first 48 kept");
		trc_mask(&r);
		sb_init(&sb, t, sizeof t);
		trc_raw(&sb, &r);
		expect(ok && !has(t, sb.len, "43414e415259") && sb.len > 200u, "L11 reader: an extended ONU-G message of 100 bytes is "
		       "whole, not cut, marked from its content to its end, and --mask blanks it all");
	}
	/* L12 --since / --last / skipped over format 3 */
	olog_init(lg, sizeof lg, 0, 1);
	for (seq = 1; seq <= 20000u; seq++) {
		u32 len = wsize(seq);
		pat(m, seq, len);
		olog_put(lg, seq & 1u, 0, 0, seq, 0, m, len, NULL, 0);
	}
	expect(trc_load(lg, sizeof lg, lwork, sizeof lwork, &s3, &i3) == 0 && i3.head == 20000u && s3.count == i3.held &&
	       s3.skipped == 0u, "L12 reader: a full log: every record it holds, nothing skipped");
	trc_select(&s3, true, 19990u, 0);
	ok = s3.hi - s3.lo == 10u && s3.ix[2u * s3.lo] == 19990u;
	trc_select(&s3, false, 0, 5);
	ok = ok && s3.hi - s3.lo == 5u && s3.ix[2u * s3.lo] == 19995u;
	trc_select(&s3, true, 20000u, 0);
	expect(ok && s3.hi == s3.lo && s3.skipped == 0u, "L12 reader: --since / --last select by seq");
	lap_records = 40;
	expect(trc_load(lg, sizeof lg, lwork, sizeof lwork, &s3, &i3) == 0 && s3.skipped > 0u &&
	       s3.skipped == i3.held - s3.count, "L12 reader: records released while it copied count as skipped");
}

/*@ ---- TASKS #737 (W1157): the KEPT logs (src/common/omci_keep.h) driven as omcid_sys_log.c drives them: every record into
 * omci.log (lg), then okeep_record. K1-K16; each name says the rule. */
static u8 kbuf[OKEEP_N][OLOG_KEEP_PIN_BYTES] __attribute__((aligned(8)));
static u32 kmade[OKEEP_N];
static u32 kfail;                                 /* 1: the next fresh() fails (a file that cannot be made) */
static void *kfresh(void *u, u32 which, u32 now_s)
{
	(void)u;
	if (kfail) { kfail = 0; return NULL; }
	memset(kbuf[which], 0, okeep_bytes(which));
	olog_init_fresh(kbuf[which], okeep_bytes(which), now_s, which + 1u);
	kmade[which]++;
	return kbuf[which];
}
static struct okeep K;
static u32 kput(u32 dir, u32 flags, const u8 *m, u32 len, u32 sec)
{
	u32 f = flags | (len >= 4u && m[3] == OMIO_DEV_EXT ? OLOG_F_EXT : 0u);
	u32 seq = olog_put(lg, dir, f, dir ? 1u : 3u, sec, 0, m, len, NULL, 0);
	okeep_record(&K, lg, seq, dir, f, dir ? 1u : 3u, sec, 0, m, len);
	return seq;
}
/* a baseline request (tci, action, class, content) and its answer (result r; -1: no answer) at sec */
static u32 kreq(u16 tci, u32 act, u32 cls, const u8 *c, u32 clen, s32 r, u32 sec)
{
	static u8 m[48];
	u32 seq;
	msg(m, OMIO_MT_AR | act, cls, 0, c, clen, true);
	m[0] = (u8)(tci >> 8); m[1] = (u8)tci;
	seq = kput(OMIO_DIR_DOWN, 0, m, 48, sec);
	if (r >= 0) {
		u8 res = (u8)r;
		msg(m, OMIO_MT_AK | act, cls, 0, &res, 1, false);
		m[0] = (u8)(tci >> 8); m[1] = (u8)tci;
		(void)kput(OMIO_DIR_UP, 0, m, 44, sec);
	}
	return seq;
}
static u32 krecs(const void *map, u32 *flags_or)
{
	const struct olog_hdr *h = map;
	u32 n = 0, sz, p;
	if (flags_or) *flags_or = 0;
	for (p = 0; p < h->wpos; p += sz) {
		const struct olog_rec *r = okeep_rec_at(map, p, &sz);
		if (!sz) break;
		if (r) { n++; if (flags_or) *flags_or |= r->flags; }
	}
	return n;
}
static const struct olog_rec *krec(const void *map, u32 i)
{
	const struct olog_hdr *h = map;
	u32 sz, p;
	for (p = 0; p < h->wpos; p += sz) {
		const struct olog_rec *r = okeep_rec_at(map, p, &sz);
		if (!sz) break;
		if (r && !i--) return r;
	}
	return NULL;
}

static void t_keep(void)
{
	static u8 m[OLOG_MSG_MAX];
	struct olog_hdr *F = (struct olog_hdr *)(void *)kbuf[OKEEP_FIRST], *L = (struct olog_hdr *)(void *)kbuf[OKEEP_LATEST],
			*R = (struct olog_hdr *)(void *)kbuf[OKEEP_REFUSED];
	const struct olog_rec *r;
	struct trc_src s;
	struct trc_info inf;
	u32 s_id, s_reset, head1, n, fl, t;
	bool ok;

	memset(&K, 0, sizeof K);
	K.fresh = kfresh;
	olog_init(lg, sizeof lg, 0, 1);
	/* K16 a fresh kept log writes its header only (tmpfs: the pages it holds, not its size) */
	kbuf[OKEEP_FIRST][64] = 0x5a;
	olog_init_fresh(kbuf[OKEEP_FIRST], OLOG_KEEP_PIN_BYTES, 9, OLOG_KIND_FIRST);
	expect(kbuf[OKEEP_FIRST][64] == 0x5a && olog_check(kbuf[OKEEP_FIRST], OLOG_KEEP_PIN_BYTES) == 0 && F->kind == OLOG_KIND_FIRST &&
	       F->head == 0u && F->tseq == 1u, "K16 keep: olog_init_fresh writes the header only, and makes a valid empty log");
	memset(kbuf, 0, sizeof kbuf);

	/* K1 before any MIB reset: nothing is kept (a request at t=40 and one at t=100, both answered) */
	(void)kreq(0x0101, OMIO_ACT_GET, 256, (const u8 *)"\x80\x00", 2, 0, 40);
	s_id = kreq(0x0102, OMIO_ACT_GET, 257, (const u8 *)"\x40\x00", 2, 0, 100);
	expect(!kmade[OKEEP_FIRST] && !kmade[OKEEP_LATEST] && !kmade[OKEEP_REFUSED] && !K.open,
	       "K1 keep: no MIB reset yet, no refusal: no kept log is made");
	/* K2 the OLT's MIB reset opens the first pin, with the pre-roll (the 60 s before it: t=100, not t=40) */
	s_reset = kreq(0x0103, OMIO_ACT_RESET, OMIO_CLASS_DATA, NULL, 0, 0, 110);
	r = krec(F, 0);
	expect(kmade[OKEEP_FIRST] == 1u && K.open == OKEEP_FIRST + 1u && F->opened_s == 110u && F->tseq == s_id && r && r->seq == s_id &&
	       r->sec == 100u && krecs(F, NULL) == 4u && F->head == s_reset + 1u,
	       "K2 keep: the MIB reset opens the first pin: the identification 10 s before it (and its answer) first, nothing older than 60 s");
	/* K3 the burst: numbered as in omci.log; K4 a MIB reset inside it stays in it */
	for (t = 111; t < 150; t++) (void)kreq((u16)(0x0200 + t), OMIO_ACT_SET, 84, (const u8 *)"\x80\x00", 2, 0, t);
	(void)kreq(0x0300, OMIO_ACT_RESET, OMIO_CLASS_DATA, NULL, 0, 0, 150);
	head1 = ((struct olog_hdr *)(void *)lg)->head;
	expect(F->head == head1 && krecs(F, NULL) == head1 - s_id + 1u && !kmade[OKEEP_LATEST] && K.open == OKEEP_FIRST + 1u,
	       "K3+K4 keep: every record of the burst is in the pin with omci.log's numbers; a MIB reset inside it begins no new one");
	/* K5 60 s without an OLT message: the pin ends QUIET, and the message after the silence is not in it */
	(void)kreq(0x0301, OMIO_ACT_GET, 263, (const u8 *)"\x80\x00", 2, 0, 210);
	expect(F->state == OLOG_END_QUIET && F->head == head1 && !K.open, "K5 keep: 60 s without an OLT message ends the pin (QUIET), "
	       "the next message stays out");
	/* K6 a later MIB reset: the LATEST pin; the first one is never touched again */
	s_reset = kreq(0x0302, OMIO_ACT_RESET, OMIO_CLASS_DATA, NULL, 0, 0, 300);
	r = krec(L, 0);
	expect(kmade[OKEEP_LATEST] == 1u && kmade[OKEEP_FIRST] == 1u && K.open == OKEEP_LATEST + 1u && L->opened_s == 300u &&
	       F->head == head1 && F->state == OLOG_END_QUIET && r && r->seq == s_reset && L->kind == OLOG_KIND_LATEST,
	       "K6 keep: a later MIB reset opens the latest pin (nothing within 60 s before it: the reset first); the first is kept as it was");
	/* K7 a refusal: the request's WHOLE bytes, then the answer; the same request again (another TCI) is not added; another
	 * test select is */
	(void)kreq(0x1111, 18, 263, (const u8 *)"\x07", 1, 3, 301);
	ok = kmade[OKEEP_REFUSED] == 1u && krecs(R, NULL) == 2u && (r = krec(R, 0)) && r->dir == OMIO_DIR_DOWN && r->len == 48u &&
	     okeep_msg(r)[8] == 0x07 && okeep_be16(okeep_msg(r)) == 0x1111 && (r = krec(R, 1)) && r->dir == OMIO_DIR_UP &&
	     okeep_result(okeep_msg(r), r->len) == 3;
	(void)kreq(0x1112, 18, 263, (const u8 *)"\x07", 1, 3, 302);
	ok = ok && krecs(R, NULL) == 2u;
	(void)kreq(0x1113, 18, 263, (const u8 *)"\x01", 1, 3, 303);
	(void)kreq(0x1114, 18, 263, (const u8 *)"\x01", 1, 6, 303);       /* the same request, another answer: distinct */
	expect(ok && krecs(R, NULL) == 6u && R->kind == OLOG_KIND_REFUSED,
	       "K7 keep: a refused request is kept whole with its answer; a repeat (another TCI) is not; another test select or answer is");
	/* K8 an answer of 0 is no refusal; an answer with no result byte (MIB upload) is none either */
	(void)kreq(0x1115, OMIO_ACT_GET, 263, (const u8 *)"\x80\x00", 2, 0, 304);
	(void)kreq(0x1116, OMIO_ACT_MIB_UPLOAD, OMIO_CLASS_DATA, NULL, 0, 5, 304);   /* (byte 8 of an upload answer: a count) */
	expect(krecs(R, NULL) == 6u, "K8 keep: a success, and an answer whose action carries no result, are not refusals");
	/* K9 a request with no answer: kept (NOANSWER) once OKEEP_PEND later requests came; K10 one the OLT sends again: at once */
	(void)kreq(0x3333, OMIO_ACT_GET, 262, (const u8 *)"\x80\x00", 2, -1, 305);
	ok = krecs(R, NULL) == 6u;
	for (n = 0; n < OKEEP_PEND; n++) (void)kreq((u16)(0x3400 + n), OMIO_ACT_GET, 262, (const u8 *)"\x40\x00", 2, 0, 305);
	ok = ok && krecs(R, &fl) == 7u && (fl & OLOG_F_NOANSWER) && (r = krec(R, 6)) && okeep_be16(okeep_msg(r)) == 0x3333;
	(void)kreq(0x4444, OMIO_ACT_SET, 262, (const u8 *)"\x80\x00\x01", 3, -1, 306);
	(void)kreq(0x4444, OMIO_ACT_SET, 262, (const u8 *)"\x80\x00\x01", 3, 0, 306);
	expect(ok && krecs(R, NULL) == 8u && (r = krec(R, 7)) && okeep_be16(okeep_msg(r)) == 0x4444 && (r->flags & OLOG_F_NOANSWER),
	       "K9+K10 keep: an unanswered request is kept alone (no answer) when OKEEP_PEND later ones came, or when its TCI comes again");
	/* K11 an injected answer (INTERNAL) is not the OLT request's answer */
	msg(m, OMIO_MT_AR | OMIO_ACT_SET, 84, 0, (const u8 *)"\x80\x00", 2, true);
	m[0] = 0x55; m[1] = 0x55;
	(void)kput(OMIO_DIR_DOWN, 0, m, 48, 307);
	msg(m, OMIO_MT_AK | OMIO_ACT_SET, 84, 0, (const u8 *)"\x03", 1, false);
	m[0] = 0x55; m[1] = 0x55;
	(void)kput(OMIO_DIR_UP, OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL, m, 44, 307);
	(void)kput(OMIO_DIR_UP, 0, m, 44, 307);
	expect(krecs(R, NULL) == 10u && (r = krec(R, 9)) && !(r->flags & OLOG_F_INTERNAL),
	       "K11 keep: an injected (INTERNAL) answer is not matched; the OLT's answer is");
	/* K12 600 s after its reset, the OLT still talking every 30 s: the pin ends CAP */
	for (t = 330; t <= 900; t += 30) (void)kreq((u16)(0x5000 + t), OMIO_ACT_GET, 263, (const u8 *)"\x80\x00", 2, 0, t);
	expect(L->state == OLOG_END_CAP && !K.open, "K12 keep: 600 s after its MIB reset, the OLT still talking: the pin ends (CAP)");
	/* K13 a pin that fills: what does not fit is counted; the OLT's next reset ends it FULL and begins the next latest pin */
	(void)kreq(0x6000, OMIO_ACT_RESET, OMIO_CLASS_DATA, NULL, 0, 0, 1000);
	pat(m, 1, 1500);
	m[3] = OMIO_DEV_EXT;
	for (n = 0; n < 100u; n++) (void)kput(OMIO_DIR_DOWN, 0, m, 1500, 1001);
	ok = L->not_kept > 0u && !L->state && kmade[OKEEP_LATEST] == 2u && L->wpos <= L->data_size;
	head1 = L->head;
	(void)kreq(0x6001, OMIO_ACT_RESET, OMIO_CLASS_DATA, NULL, 0, 0, 1002);
	expect(ok && head1 == ((struct olog_hdr *)(void *)lg)->head - 2u && kmade[OKEEP_LATEST] == 3u && L->state == OLOG_END_OPEN &&
	       L->opened_s == 1002u && K.open == OKEEP_LATEST + 1u,
	       "K13 keep: a full pin counts what it could not keep (its numbering whole); the next reset begins a new latest pin");
	/* K14 a pin kept across an omcid restart: attach finds it open, with its newest OLT message's time */
	(void)kreq(0x6002, OMIO_ACT_GET, 263, (const u8 *)"\x80\x00", 2, 0, 1010);
	{
		struct okeep K2;
		memset(&K2, 0, sizeof K2);
		for (n = 0; n < OKEEP_N; n++) K2.map[n] = kbuf[n];
		okeep_attach(&K2);
		expect(K2.open == OKEEP_LATEST + 1u && K2.last_down_s == 1010u, "K14 keep: a restarted omcid finds the open pin and its last OLT message");
	}
	/* K15 omci.log made anew under omcid: its numbering restarts, the open pin ends GAP; a fresh() that fails keeps nothing */
	olog_init(lg, sizeof lg, 0, 1);
	(void)kreq(0x6003, OMIO_ACT_GET, 263, (const u8 *)"\x80\x00", 2, 0, 1011);
	ok = L->state == OLOG_END_GAP && !K.open;
	kfail = 1;
	(void)kreq(0x6004, OMIO_ACT_RESET, OMIO_CLASS_DATA, NULL, 0, 0, 1012);
	expect(ok && !K.open && kmade[OKEEP_LATEST] == 3u && L->state == OLOG_END_GAP,
	       "K15 keep: omci.log made anew ends the open pin (GAP); a pin that cannot be made leaves the old file and keeps nothing");
	/* K17 the reader: a kept log loads like omci.log, with its words; --hex's line */
	expect(trc_load(kbuf[OKEEP_REFUSED], OLOG_KEEP_REFUSED_BYTES, lwork, sizeof lwork, &s, &inf) == 0 && inf.kind == OLOG_KIND_REFUSED &&
	       s.count == krecs(R, NULL) && s.skipped == 0u &&
	       trc_load(kbuf[OKEEP_FIRST], OLOG_KEEP_PIN_BYTES, lwork, sizeof lwork, &s, &inf) == 0 && inf.kind == OLOG_KIND_FIRST &&
	       inf.state == OLOG_END_QUIET && inf.opened_s == 110u && s.count == krecs(F, NULL) && s.skipped == 0u,
	       "K17 reader: a kept log reads like omci.log (every record, none skipped) with its kind / state / opened_s");
	{
		static struct trc_rec rr;
		static char t2[4096];
		strbuf sb;
		trc_load(kbuf[OKEEP_REFUSED], OLOG_KEEP_REFUSED_BYTES, lwork, sizeof lwork, &s, &inf);
		trc_get(&s, 0, &rr);
		sb_init(&sb, t2, sizeof t2);
		trc_hex(&sb, &rr);
		trc_get(&s, 6, &rr);
		trc_text(&sb, &rr);
		expect(sb.len > 20u && !strncmp(t2, "      [hex: 1111520a01070000070000", 34) && has(t2, sb.len, "]\n#") &&
		       has(t2, sb.len, " [no answer: omcid did not answer it]"),
		       "K17 reader: --hex's line holds the request's bytes; an unanswered request's header says so");
	}
}

int main(int argc, char **argv, char **envp)
{
	(void)argc;
	(void)argv;
	(void)envp;
	t_redact();
	t_decode();
	t_create();
	t_log();
	t_keep();
	SAY("trace_test: %s (%d checks, %d failed)\n", fails ? "FAILED" : "PASSED", checks, fails);
	return fails ? 1 : 0;
}
