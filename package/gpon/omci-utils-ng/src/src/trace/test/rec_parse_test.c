/* SPDX-License-Identifier: GPL-2.0-only */
/*@ rec_parse_test.c — the recording parser (src/trace/rec_parse.c; `omci_rules replay`'s until TASKS #672) against the REAL
 * renderers of the
 * recorder's reader (src/trace/trace_dec.c trc_text / trc_raw), host build with ASan/UBSan (E3, W671).
 *
 * For a deterministic set of records — every message shape the decoder lays out (Set / Get / Get current data requests, Create
 * requests (W996: their set-by-create body, baseline and extended), Get answers, MIB upload next answers, AVCs, alarms, results of every action, MIB upload answers, extended messages, truncated
 * ones) over every class trc_attr_table decodes and some it does not, with random content — each record is rendered as text
 * and as raw, both unmasked and masked, and parsed back:
 *   SOUND     every bit the parser says it knows equals the record's bit (the property the replay's verdicts rest on);
 *   COMPLETE  the header words (tci, type, device, class, instance) are known in every non-short text record; every value
 *             byte of every attribute the text printed is known (a masked one is NOT); a raw record is fully known except
 *             the marked bytes of a masked secret record;
 *   SHAPE     seq, direction, length and the recorded flags (changed / dropped / injected / truncated / extended) come back.
 * Plus: the scrubbed shapes pon_watch writes ([blanked by pon_watch: credential], [masked: personal, no consent], header-only
 * dumps), several dumps concatenated with an overlap (dedupe by seq), and an empty / unparsable input (0 records).
 * rc 0 all pass, 1 a failure. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "rec_parse.h"
#include "trace_dec.h"
#include "str/str.h"
#include <errno.h>

static int fails, checks;
#define EXPECT(c, ...) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

static u32 rng = 12345u;
static u32 rnd(void) { rng = rng * 1103515245u + 12345u; return rng >> 8; }

static char buf[1u << 20];
static struct rp_rec out[4096];

/* render one record (text or raw, masked or not) into sb with the dump header omci_trace prints */
static void render(strbuf *sb, struct trc_rec *r, bool raw, bool mask)
{
	if (mask) trc_mask(r);
	if (raw) trc_raw(sb, r);
	else trc_text(sb, r);
}

static u32 popc8(u8 v) { u32 n = 0; while (v) { n += v & 1u; v >>= 1; } return n; }

/*@ the classes: every decoded one and three that are not; W996: and creatable ones trc_attr_table does not decode (the MAC
 * bridge 45, the GEM IWTP 266, the multicast subscriber's 65531), the credential class 148 (creatable, every byte secret) and the
 * circuit pack 6 (creatable, walked) */
static const u16 classes[] = { 2, 7, 11, 47, 84, 130, 131, 171, 256, 257, 262, 268, 309, 329, 263, 65530, 350, 45, 266, 65531, 148,
			       6 };

static void make(struct trc_rec *r, u32 seq, u32 shape, u16 cls)
{
	u8 *m = r->msg;
	memset(r, 0, sizeof *r);
	r->n = 48;                                   /* a baseline message as the reader holds it */
	r->seq = seq;
	r->clock_s = rnd() % 5000u;
	for (u32 i = 0; i < 48; i++) m[i] = (u8)rnd();
	m[3] = OMIO_DEV_BASE;
	m[4] = (u8)(cls >> 8);
	m[5] = (u8)cls;
	r->len = 48;
	r->dir = 0;
	switch (shape) {
	case 0: m[2] = OMIO_MT_AR | OMIO_ACT_SET; break;                         /* Set request */
	case 1: m[2] = OMIO_MT_AR | OMIO_ACT_GET; break;                         /* Get request */
	case 2: m[2] = OMIO_MT_AK | OMIO_ACT_GET; m[8] = (u8)(rnd() % 10u); r->dir = 1; r->len = 44; break;   /* Get answer */
	case 3: m[2] = OMIO_MT_AK | OMIO_ACT_MIB_UPLOAD_NEXT; m[4] = 0; m[5] = 2; m[8] = (u8)(cls >> 8); m[9] = (u8)cls;
		r->dir = 1; r->len = 44; break;                                  /* upload next answer */
	case 4: m[2] = 17; r->dir = 1; r->len = 44; break;                       /* AVC */
	case 5: m[2] = 16; r->dir = 1; r->len = 44; break;                       /* alarm */
	case 6: m[2] = (u8)(OMIO_MT_AK | (4u + 2u * (rnd() % 3u))); m[8] = (u8)(rnd() % 10u); r->dir = 1; r->len = 44; break;
	case 7: m[2] = OMIO_MT_AK | OMIO_ACT_MIB_UPLOAD; m[4] = 0; m[5] = 2; r->dir = 1; r->len = 44; break;
	case 8: m[2] = OMIO_MT_AR | 28u; break;                                   /* Get current data request */
	case 9: m[2] = OMIO_MT_AR | OMIO_ACT_SET; m[3] = OMIO_DEV_EXT; r->flags |= OMIO_TRF_EXT; break;   /* extended */
	case 10: m[2] = OMIO_MT_AK | OMIO_ACT_SET; m[8] = (u8)(rnd() % 10u); r->dir = 1; r->len = 200; r->flags |= OMIO_TRF_TRUNC;
		break;                                                           /* truncated */
	case 11: m[2] = (u8)(OMIO_MT_AK | (rnd() % 32u)); m[8] = (u8)(rnd() % 16u); r->dir = 1; r->len = 44; break;
	case 13: m[2] = OMIO_MT_AR | OMIO_ACT_CREATE; break;                     /* Create request (set-by-create body) */ /*@ W996 */
	case 14: m[2] = OMIO_MT_AR | OMIO_ACT_CREATE; m[3] = OMIO_DEV_EXT; m[8] = 0; m[9] = (u8)(rnd() % 39u);
		r->flags |= OMIO_TRF_EXT; break;                                 /* extended Create, a content of 0..38 bytes */
	default: m[2] = (u8)(rnd() & 0x7fu); break;                              /* any type (DB clear) */
	}
	if (r->dir) {
		if (r->len == 44u) { m[40] = 0; m[41] = 0; m[42] = 0; m[43] = 0x28; for (u32 i = 44; i < 48; i++) m[i] = 0; }
		/*@ the draws of the generator before W1099 are kept, so every case stays the case it was: a 1-in-7 draw that set
		 * CHANGED (gone with the rules) now leaves the record as it is; DROPPED is always with INTERNAL (the one held kind) */
		if (rnd() % 7u == 0u) { /* (was CHANGED) */ }
		else if (rnd() % 9u == 0u) { (void)(rnd() & 1u); r->flags |= OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL; }
	}
	/* the masks and the values that the decoder walks: a mask whose attributes fit (and sometimes do not) */
	if (shape == 0 || shape == 1 || shape == 4 || shape == 8) { m[8] = (u8)rnd(); m[9] = (u8)rnd(); }
	/* the text form ASSUMES (G.988 baseline) DB = 0 and a zero reserved high nibble in the result byte: the records keep
	 * to it, so SOUND below is exact */
	m[2] &= 0x7f;
	if ((m[2] & (OMIO_MT_AR | OMIO_MT_AK)) == OMIO_MT_AK && ((OMIO_RESULT_ACTIONS >> (m[2] & 31u)) & 1u)) m[m[3] == OMIO_DEV_EXT ? 10 : 8] &= 0x0f;
	trc_prepare(r);
}

/* the text and raw renders must parse back SOUND and COMPLETE */
static void roundtrip(void)
{
	u32 seq = 1;
	for (u32 pass = 0; pass < 40; pass++)
		for (u32 ci = 0; ci < sizeof classes / sizeof classes[0]; ci++)
			for (u32 shape = 0; shape < 15; shape++)
				for (u32 form = 0; form < 4; form++) {
					struct trc_rec r, orig;
					strbuf sb;
					u32 lines, bad, vbad, i;
					const char *fmt;
					s32 n;
					bool raw = form & 1u, mask = (form & 2u) != 0u;
					make(&r, seq++, shape, classes[ci]);
					orig = r;
					sb_init(&sb, buf, sizeof buf);
					sb_printf(&sb, "# omci_trace: 1 record(s) shown, 1 written since the ring was created (it holds the "
						     "last 1023), 0 skipped (being written or overwritten); recording ON%s\n",
						     mask ? "; credentials MASKED" : "");
					render(&sb, &r, raw, mask);
					n = rp_parse(buf, sb.len, out, 4, &lines, &bad, &vbad, &fmt);
					EXPECT(n == 1 && bad == 0, "class %u shape %u form %u: %d record(s), %u bad line(s)\n%s",
					       classes[ci], shape, form, n, bad, buf);
					if (n != 1) continue;
					EXPECT(out[0].seq == orig.seq && out[0].dir == orig.dir && out[0].clock_s == orig.clock_s,
					       "class %u shape %u form %u: seq/dir/clock", classes[ci], shape, form);
					EXPECT(out[0].len == orig.len || (!raw && orig.len == 48u && !orig.dir),
					       "class %u shape %u form %u: len %u vs %u", classes[ci], shape, form, out[0].len, orig.len);
					EXPECT((out[0].flags & (OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL | OMIO_TRF_EXT | OMIO_TRF_TRUNC)) ==
					       (orig.flags & (OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL | OMIO_TRF_EXT | OMIO_TRF_TRUNC)),
					       "class %u shape %u form %u: flags 0x%02x vs 0x%02x\n%s", classes[ci], shape, form,
					       out[0].flags, orig.flags, buf);
					for (i = 0; i < 48; i++) {
						u8 kn = out[0].known[i];
						u8 truth = orig.msg[i];
						EXPECT((out[0].msg[i] & kn) == (truth & kn),
						       "class %u shape %u form %u: byte %u known 0x%02x parsed 0x%02x true 0x%02x\n%s",
						       classes[ci], shape, form, i, kn, out[0].msg[i], truth, buf);
					}
					if (raw) {
						u32 marked = 0;
						for (i = 0; i < 48 && i < orig.len; i++) {
							if (mask && orig.smap[i]) { marked++; continue; }
							EXPECT(out[0].known[i] == 0xff, "raw class %u shape %u: byte %u not known", classes[ci],
							       shape, i);
						}
						if (mask && orig.secret) for (i = 0; i < 48; i++)
							EXPECT(!orig.smap[i] || out[0].known[i] == 0, "raw masked: secret byte %u known", i);
						(void)marked;
					} else {
						for (i = 0; i < 8; i++)
							EXPECT(popc8(out[0].known[i]) >= (i == 2 ? 7u : 8u), "text: header byte %u not known", i);
						/* every attribute line the text printed with a value: its bytes are known (unless masked) */
						{
							char *ln = buf;
							u32 vals = 0, masked = 0;
							while ((ln = strstr(ln, "\n      attr "))) {
								ln++;
								if (strstr(ln, " = [masked]") && strstr(ln, " = [masked]") < strchr(ln, '\n')) masked++;
								else if (strstr(ln, " = ") && strstr(ln, " = ") < strchr(ln, '\n')) vals++;
							}
							EXPECT(vbad == masked, "text class %u shape %u form %u: %u value(s) not taken, %u masked\n%s",
							       classes[ci], shape, form, vbad, masked, buf);
						}
						/* a baseline Create of a creatable class prints its WHOLE set-by-create body (no
						 * mask to choose from): every content byte of it is known, unless the record is masked */ /*@ W996 */
						if (shape == 13 && !(mask && orig.secret)) {
							u32 na, sm, tot = 0, off = 8;
							const struct trc_attr *t = trc_sbc_table(classes[ci], &na, &sm);
							for (u32 a = 0; t && a < na; a++) {
								if (!(sm & (0x8000u >> a))) continue;
								tot += t[a].size;
								/* (a VLAN filter list's CFI bit is not printed: 0xef on each TCI's high byte) */
								for (i = 0; i < t[a].size && off + i < 40u; i++)
									EXPECT(out[0].known[off + i] == (t[a].type == TRC_VF && !(i & 1u) ? 0xef : 0xff),
									       "text Create class %u form %u: body byte %u not known\n%s",
									       classes[ci], form, off + i, buf);
								off += t[a].size;
							}
							EXPECT(!t || tot > 0, "Create class %u: an empty layout", classes[ci]);
						}
					}
				}
}

/* the scrubbed shapes pon_watch / tester_report.py write, header-only dumps, and overlapping dumps */
static void scrubbed(void)
{
	static const char txt[] =
		"# pon_watch tick=0 uptime=2158.32\n"
		"===== omci-trace: /opt/lantiq/bin/omci_trace --mask --last 1023 =====\n"
		"# omci_trace: 3 record(s) shown, 3 written since the ring was created (it holds the last 1023), 0 skipped; recording ON; credentials MASKED\n"
		"#7 t=54s up ONU>OLT tci=0xfa24 Get response class 256 (ONU-G) inst 0x0000 result 0 (success) mask 0x2000 [masked] [secret]\n"
		"      attr 3 Serial number = [blanked by pon_watch: credential]\n"
		"#5 t=54s up ONU>OLT tci=0xfa23 Get response class 256 (ONU-G) inst 0x0000 result 0 (success) mask 0xc000\n"
		"      attr 1 Vendor id = \"SPGA\"\n"
		"      attr 2 Version = \"CC4.A\"\n"
		"#6 t=54s down OLT>ONU tci=0xfa24 Get request class 256 (ONU-G) inst 0x0000 mask 0x2000\n"
		"# omci-trace: 2 credential attribute value(s) blanked by pon_watch\n"
		"===== omci-trace: /opt/lantiq/bin/omci_trace --mask --since 6 =====\n"
		"#7 t=54s up ONU>OLT tci=0xfa24 Get response class 256 (ONU-G) inst 0x0000 result 0 (success) mask 0x2000 [masked] [secret]\n"
		"#8 t=55s down OLT>ONU tci=0x0101 Set request class 171 (Extended VLAN tagging operation configuration data) inst 0x0101 mask 0x0400\n"
		"      attr 6 Received frame VLAN tagging operation table = [masked: personal, no consent]\n"
		"#9 t=55s up ONU>OLT tci=0xb3dd Create response class 171 (Extended VLAN tagging operation configuration data) inst 0x0101 result 0 (success) [not sent: the answer to a message the OLT did not send]\n";
	u32 lines, bad, vbad;
	const char *fmt;
	s32 n = rp_parse(txt, sizeof txt - 1, out, 16, &lines, &bad, &vbad, &fmt);
	EXPECT(n == 5 && bad == 0 && vbad == 2 && fmt && !strcmp(fmt, "text"), "scrubbed: %d records, %u bad, %u values not taken",
	       n, bad, vbad);
	EXPECT(out[0].seq == 5 && out[1].seq == 6 && out[2].seq == 7 && out[3].seq == 8 && out[4].seq == 9, "scrubbed: sorted by seq");
	EXPECT(!memcmp(out[0].msg + 11, "SPGACC4.A\0\0\0\0\0\0\0\0\0", 18) && out[0].known[11] == 0xff && out[0].known[28] == 0xff,
	       "scrubbed: ONU-G vendor + version placed and known (with the version's trailing zeros)");
	EXPECT(out[2].known[11] == 0 && out[2].known[18] == 0, "scrubbed: a blanked serial is unknown");
	EXPECT(out[3].known[10] == 0 && out[3].known[8] == 0xff && out[3].msg[8] == 0x04, "scrubbed: a masked value is unknown, its mask known");
	EXPECT((out[4].flags & (OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL)) == (OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL),
	       "scrubbed: the injected-answer drop is recorded");
	n = rp_parse("", 0, out, 16, &lines, &bad, &vbad, &fmt);
	EXPECT(n == 0 && fmt == NULL, "empty input: 0 records, no format");
	n = rp_parse("hello\n#x\n12 abc\n", 16, out, 16, &lines, &bad, &vbad, &fmt);
	EXPECT(n == 0 && bad == 1, "garbage: 0 records, 1 record-shaped line not parsed (%d, %u)", n, bad);
}

int main(void)
{
	roundtrip();
	scrubbed();
	fprintf(stderr, "rec_parse_test: %d check(s), %d failure(s)\n", checks, fails);
	return fails ? 1 : 0;
}
