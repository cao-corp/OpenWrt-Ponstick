/* SPDX-License-Identifier: GPL-2.0-only */
/*@ rec_parse.c — the OMCI recording parser (rec_parse.h; `omci_rules replay`'s until TASKS #672 deleted the rules engine, W975).
 * PURE (no syscall): the host test links it with trace_dec.c and checks it against the REAL renderers
 * (src/trace/test/rec_parse_test.c: every record rendered by trc_text / trc_raw parses back to the same bytes wherever it says
 * it knows them).
 *
 * Accepted: omci_trace's text (also as pon_watch / tester_report.py scrubbed it: blanked or masked values, header-only
 * recordings, several dumps concatenated) and omci_trace --raw. Each record keeps a per-BIT known mask:
 *   text  the header words (tci, message type, device, class, instance), the result byte, the masks, the uploaded class /
 *         instance, the upload count, and each attribute value the decoder printed (trc_attr_table's layouts; a Create
 *         request's set-by-create values by trc_sbc_table's, W996 — absent from a recording made before it) — a printed
 *         string also fixes its trailing zero bytes (put_text drops only NULs). Unknown: every other content byte, a value
 *         printed as [masked]/[blanked …], the CFI bit of a VLAN filter TCI (the text prints vid/prio only), the trailer.
 *         ASSUMED (INFERENCE, G.988 baseline): the message type's DB bit is 0 and the result byte's reserved high nibble is 0.
 *   raw   all 48 bytes, except the bytes the credential rule (omio_trace_secret_map) marks on a [secret] record of a MASKED
 *         dump (zeros there are the mask, not the value).
 * Records are sorted by seq; a seq seen twice keeps its first copy (dumps taken with --since overlap at most at the edge). */
#include "rec_parse.h"
#include "trace_dec.h"
#include "base/base.h"
#include <string.h>

static bool sw(const char *s, const char *e, const char *pre)
{
	u32 n = (u32)strlen(pre);
	return (u32)(e - s) >= n && !memcmp(s, pre, n);
}

/* a decimal number at *p (advanced); false when none */
static bool dec(const char **p, const char *e, u32 *out)
{
	const char *s = *p;
	u64 v = 0;
	if (s >= e || *s < '0' || *s > '9') return false;
	while (s < e && *s >= '0' && *s <= '9') {
		v = v * 10u + (u32)(*s - '0');
		if (v > 0xffffffffu) return false;
		s++;
	}
	*out = (u32)v;
	*p = s;
	return true;
}

/* "0x" + hex digits at *p */
static bool hex0x(const char **p, const char *e, u32 *out)
{
	const char *s = *p;
	u32 v = 0, n = 0;
	if (!sw(s, e, "0x")) return false;
	s += 2;
	while (s < e && hex_digit(*s) >= 0 && n < 8) { v = v << 4 | (u32)hex_digit(*s); s++; n++; }
	if (!n) return false;
	*out = v;
	*p = s;
	return true;
}

/* the first occurrence of needle in [s, e) */
static const char *find(const char *s, const char *e, const char *needle)
{
	u32 n = (u32)strlen(needle);
	for (; s + n <= e; s++)
		if (!memcmp(s, needle, n)) return s;
	return NULL;
}

static void put(struct rp_rec *r, u32 off, u32 v, u32 nbytes)
{
	for (u32 i = 0; i < nbytes; i++)
		if (off + i < RP_MSG) {
			r->msg[off + i] = (u8)(v >> (8u * (nbytes - 1u - i)));
			r->known[off + i] = 0xff;
		}
}

/* A MASKED record: trc_mask zeroed every byte the credential rule (omio_trace_secret_map) marked on the ORIGINAL bytes, and
 * the rule's positions may depend on values that are now zero (padding past the last attribute is marked when it is not
 * zero). So the positions are taken as the union of the rule over the record as parsed and over the same bytes with every
 * zero byte made 0xff; each of them becomes unknown. Over-marking only loses knowledge, never invents it. */
static void masked_unknown(struct rp_rec *r, u8 map[OMIO_TRACE_MSG])
{
	u8 alt[OMIO_TRACE_MSG], m2[OMIO_TRACE_MSG];
	u32 i;
	memset(map, 0, OMIO_TRACE_MSG);
	memset(m2, 0, sizeof m2);
	omio_trace_secret_map(r->msg, r->len, map);
	for (i = 0; i < OMIO_TRACE_MSG; i++) alt[i] = i >= 8u && !r->msg[i] ? 0xffu : r->msg[i];
	omio_trace_secret_map(alt, r->len, m2);
	for (i = 0; i < OMIO_TRACE_MSG; i++) map[i] |= m2[i];
	for (i = 8; i < RP_MSG; i++)
		if (map[i]) { r->known[i] = 0; r->msg[i] = 0; }
}

/* ---- the text form ---- */
struct txstate {                      /* the record whose attribute lines may follow */
	struct rp_rec *r;
	bool active;
	u32 cls, mask, v0, v1;
	bool values;
	bool create;                  /* a Create request — its values are the class's set-by-create layout, no mask */ /*@ W996 */
	bool masked;                  /* the record was masked (masked_unknown ran) */
	u8 map[OMIO_TRACE_MSG];       /* masked_unknown's positions */
};

/* the layout trace_dec.c's layout() gives the record (same rules: the value area of each message shape) */
static void tx_layout(struct txstate *t, struct rp_rec *r, u32 hdr_cls, u32 action, bool ar, bool ak, bool ext,
		      bool has_mask, u32 mask, bool upload, u32 up_cls)
{
	/* extended: the content length (bytes 8..9) is not printed, so the area runs to the end of the recorded bytes — the
	 * decoder printed only the attributes that fit its real end */
	u32 c0 = ext ? 10u : 8u, cend = ext ? RP_MSG : 40u;
	t->r = r;
	t->active = true;
	t->values = false;
	t->create = false;
	t->cls = upload ? up_cls : hdr_cls;
	t->mask = has_mask ? mask : 0;
	t->v0 = t->v1 = 0;
	if (ar && !ak && action == OMIO_ACT_CREATE) {           /* trace_dec's layout() — the set-by-create values */ /*@ W996 */
		u32 na, sm;
		t->create = trc_sbc_table(t->cls, &na, &sm) != NULL;
		t->values = t->create; t->mask = sm; t->v0 = c0; t->v1 = cend;
	} else if (ar && !ak && (action == OMIO_ACT_SET || action == 29u)) {
		t->values = true; t->v0 = c0 + 2u; t->v1 = cend;
	} else if (ak && !ar && action == OMIO_ACT_GET) {
		t->values = true; t->v0 = c0 + 3u; t->v1 = ext ? cend : c0 + 28u;
	} else if (!ar && !ak && action == 17u) {
		t->values = true; t->v0 = c0 + 2u; t->v1 = cend;
	} else if (upload) {
		t->values = true; t->v0 = c0 + 6u; t->v1 = cend;
	}
}

/* one attribute value's text [s, e) of layout a into out (a->size bytes) and its known bits; false = not taken */
static bool attr_value(const struct trc_attr *a, const char *s, const char *e, u8 *out, u8 *kn)
{
	u32 i, n = 0, v;
	memset(out, 0, a->size);
	memset(kn, 0xff, a->size);
	if (s < e && *s == '[') return false;          /* [masked], [blanked by pon_watch: …], [masked: personal, …] */
	switch (a->type) {
	case TRC_U:
	case TRC_P: {
		const char *p = s;
		if (a->type == TRC_P ? !hex0x(&p, e, &v) : !dec(&p, e, &v)) return false;
		if (p != e) return false;
		for (i = 0; i < a->size; i++) out[i] = (u8)(a->size - 1u - i < 4u ? v >> (8u * (a->size - 1u - i)) : 0u);
		return a->size >= 4u || v >> (8u * a->size) == 0u;
	}
	case TRC_S: {
		const char *p = s;
		if (p >= e || *p != '"' || e - p < 2 || e[-1] != '"') return false;
		p++;
		while (p < e - 1) {
			u8 c;
			if (*p == '\\') {
				if (e - 1 - p < 4 || p[1] != 'x' || hex_digit(p[2]) < 0 || hex_digit(p[3]) < 0) return false;
				c = (u8)(hex_digit(p[2]) << 4 | hex_digit(p[3]));
				p += 4;
			} else {
				c = (u8)*p++;
			}
			if (n >= a->size) return false;
			out[n++] = c;
		}
		return true;                   /* the rest are the NULs put_text dropped: zero and known */
	}
	case TRC_XV:
	case TRC_H:
		if (a->type == TRC_XV) {               /* the hex before " = <the row in words>" */
			const char *q = find(s, e, " = ");
			if (q) e = q;
		}
		if ((u32)(e - s) != 2u * a->size) return false;
		for (i = 0; i < a->size; i++) {
			if (hex_digit(s[2 * i]) < 0 || hex_digit(s[2 * i + 1]) < 0) return false;
			out[i] = (u8)(hex_digit(s[2 * i]) << 4 | hex_digit(s[2 * i + 1]));
		}
		return true;
	case TRC_VF: {
		/* "vid/prio vid/prio … (vid/prio of the 12 slots)": tci = prio << 13 | cfi << 12 | vid; cfi is not printed */
		const char *p = s;
		for (i = 0; i < a->size / 2u; i++) {
			u32 vid, prio;
			if (i && (p >= e || *p++ != ' ')) return false;
			if (!dec(&p, e, &vid) || p >= e || *p++ != '/' || !dec(&p, e, &prio) || vid > 0xfffu || prio > 7u)
				return false;
			out[2 * i] = (u8)(prio << 5 | vid >> 8);
			out[2 * i + 1] = (u8)vid;
			kn[2 * i] = 0xef;      /* bit 4 of the high byte = CFI: unknown */
		}
		return true;
	}
	default:
		return false;
	}
}

/* "      attr N NAME = VALUE[ [secret]]" or "      attr N[ NAME]: reason" for the active record */
static void tx_attr(struct txstate *t, const char *s, const char *e, u32 *vbad)
{
	const struct trc_attr *tab;
	u32 na, k, a, off, idx;
	const char *p = s, *eq;
	struct rp_rec *r = t->r;
	if (!t->active || !t->values || !t->mask) return;
	while (p < e && *p == ' ') p++;
	if (!sw(p, e, "attr ")) return;
	p += 5;
	if (!dec(&p, e, &idx) || idx < 1u || idx > 16u) return;
	if (t->create) {
		u32 sm;
		tab = trc_sbc_table(t->cls, &na, &sm);
	} else {
		tab = trc_attr_table(t->cls, &na);
	}
	if (!tab) return;
	/* the offset of attribute idx by the decoder's walk */
	off = t->v0;
	for (a = 0; a + 1u < idx; a++) {
		if (!(t->mask & (0x8000u >> a))) continue;
		if (a >= na) return;
		off += tab[a].size;
	}
	if (!(t->mask & (0x8000u >> (idx - 1u))) || idx > na || off + tab[idx - 1u].size > t->v1) return;
	eq = find(p, e, " = ");
	if (!eq) return;                    /* a stop line ("…: not in this message"): nothing to place */
	{
		const char *vs = eq + 3, *ve = e;
		u8 val[32], kn[32];
		const struct trc_attr *at = &tab[idx - 1u];
		u32 tl = (u32)strlen(TRC_SECRET_TAG);
		if ((u32)(ve - vs) >= tl && !memcmp(ve - tl, TRC_SECRET_TAG, tl)) ve -= tl;
		if (at->size > sizeof val || !attr_value(at, vs, ve, val, kn)) {
			(*vbad)++;
			return;
		}
		/* a value the text PRINTED was not masked (cb_text prints [masked] for an attribute with any marked byte), so
		 * it is the real one even where masked_unknown's conservative union cleared the position */
		for (k = 0; k < at->size && off + k < RP_MSG; k++) {
			r->msg[off + k] = (u8)(val[k] & kn[k]);
			r->known[off + k] = kn[k];
		}
	}
}

/* a header line "#SEQ t=Ns up|down ONU>OLT|OLT>ONU …" (trc_text); false when the line is not one */
static bool tx_header(struct txstate *t, struct rp_rec *r, const char *s, const char *e, u32 line)
{
	const char *p = s + 1, *q, *tend;
	u32 seq, clk, tci, action = 0, hdr_cls, inst, v, up_cls = 0, mask = 0;
	bool ar = false, ak = false, ext, upload = false, has_mask = false, found;
	memset(r, 0, sizeof *r);
	t->active = false;
	if (!dec(&p, e, &seq) || !sw(p, e, " t=")) return false;
	p += 3;
	if (!dec(&p, e, &clk) || !sw(p, e, "s ")) return false;
	p += 2;
	if (sw(p, e, "up ONU>OLT ")) { r->dir = 1; p += 11; }
	else if (sw(p, e, "down OLT>ONU ")) { r->dir = 0; p += 13; }
	else return false;
	r->seq = seq;
	r->clock_s = clk;
	r->line = line;
	ext = find(p, e, " [extended]") != NULL;
	if (find(p, e, " [not sent: the answer to a message the OLT did not send]"))
		r->flags |= OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL;
	if (find(p, e, TRC_SECRET_TAG)) r->flags |= OMIO_TRF_SECRET;
	if (ext) r->flags |= OMIO_TRF_EXT;
	if (sw(p, e, "short message (")) {
		p += 15;
		if (!dec(&p, e, &v)) return false;
		r->len = (u16)(v < 0xffffu ? v : 0xffffu);
		return true;
	}
	if (sw(p, e, "device id ")) {
		p += 10;
		if (!hex0x(&p, e, &v)) return false;
		put(r, 3, v, 1);
		q = find(p, e, "), ");
		if (q) { q += 3; if (dec(&q, e, &v)) r->len = (u16)(v < 0xffffu ? v : 0xffffu); }
		return true;
	}
	if (!sw(p, e, "tci=")) return false;
	p += 4;
	if (!hex0x(&p, e, &tci) || p >= e || *p++ != ' ') return false;
	q = find(p, e, " class ");
	if (!q) return false;
	tend = q;
	if ((u32)(tend - p) > 8u && !memcmp(tend - 8, " request", 8)) { ar = true; tend -= 8; }
	else if ((u32)(tend - p) > 9u && !memcmp(tend - 9, " response", 9)) { ak = true; tend -= 9; }
	else if ((u32)(tend - p) > 8u && !memcmp(tend - 8, " (AR+AK)", 8)) { ar = ak = true; tend -= 8; }
	if (sw(p, tend, "type ")) {
		const char *d = p + 5;
		if (!dec(&d, tend, &action) || d != tend || action > 31u) return false;
	} else {
		found = false;
		for (u32 a = 0; a < 32u && !found; a++) {
			const char *nm = trc_type_name(a);
			if (nm && (u32)(tend - p) == strlen(nm) && !memcmp(p, nm, (size_t)(tend - p))) { action = a; found = true; }
		}
		if (!found) return false;
	}
	p = q + 7;
	if (!dec(&p, e, &hdr_cls)) return false;
	q = find(p, e, " inst ");
	if (!q) return false;
	p = q + 6;
	if (!hex0x(&p, e, &inst)) return false;
	put(r, 0, tci, 2);
	put(r, 2, (ar ? OMIO_MT_AR : 0u) | (ak ? OMIO_MT_AK : 0u) | action, 1);
	put(r, 3, ext ? OMIO_DEV_EXT : OMIO_DEV_BASE, 1);
	put(r, 4, hdr_cls, 2);
	put(r, 6, inst, 2);
	r->len = ext ? 48u : r->dir ? 44u : 48u;
	q = find(p, e, " [");
	{
		const char *te = q ? q : e;           /* the words before the bracket flags */
		const char *x;
		u32 c0 = ext ? 10u : 8u;
		if ((x = find(p, te, " uploads ME "))) {
			const char *y = x + 12;
			u32 ui;
			if (!dec(&y, te, &up_cls)) return false;
			y = find(y, te, " inst ");
			if (!y) return false;
			y += 6;
			if (!hex0x(&y, te, &ui)) return false;
			upload = !ext && ak && !ar && action == OMIO_ACT_MIB_UPLOAD_NEXT && hdr_cls == OMIO_CLASS_DATA;
			if (upload) { put(r, c0, up_cls, 2); put(r, c0 + 2u, ui, 2); }
			p = y;
		}
		if ((x = find(p, te, " result "))) {
			const char *y = x + 8;
			if (!dec(&y, te, &v) || v > 15u) return false;
			if (ak && !ar && ((OMIO_RESULT_ACTIONS >> action) & 1u)) put(r, c0, v, 1);
			p = y;
		}
		if ((x = find(p, te, " mask "))) {
			const char *y = x + 6;
			if (!hex0x(&y, te, &mask)) return false;
			has_mask = true;
			if (upload) put(r, c0 + 4u, mask, 2);
			else if (ak && !ar && action == OMIO_ACT_GET) put(r, c0 + 1u, mask, 2);
			else put(r, c0, mask, 2);
			p = y;
		}
		if ((x = find(p, te, " upload commands "))) {
			const char *y = x + 17;
			if (!dec(&y, te, &v)) return false;
			if (ak && !ar && action == OMIO_ACT_MIB_UPLOAD) put(r, c0, v, 2);
		}
	}
	if ((q = find(s, e, " bytes, first 48 kept]"))) {
		const char *b = q;
		while (b > s && b[-1] >= '0' && b[-1] <= '9') b--;
		if (dec(&b, e, &v)) r->len = (u16)(v < 0xffffu ? v : 0xffffu);
		r->flags |= OMIO_TRF_TRUNC;
	}
	if (!ext && r->dir && r->len == 44u) put(r, 40, 0x00000028u, 4);   /* omcid's baseline trailer (omio.h: 00 00 00 28) */
	if (find(s, e, " [masked]")) {
		/* a MASKED record: trc_mask zeroed every byte the credential rule marks — and the rule may mark a byte the header
		 * words come from (a result, a count, a mask of a class whose whole content is secret). Those printed zeros are
		 * the mask, not the value. The rule's positions depend on the header words only (omio.h: they are never marked
		 * for the classes whose values it walks), so it is run on what was parsed. */
		masked_unknown(r, t->map);
		t->masked = true;
	} else {
		t->masked = false;
	}
	tx_layout(t, r, hdr_cls, action, ar, ak, ext, has_mask, mask, upload, up_cls);
	return true;
}

/* ---- the raw form: "seq clock dir len 0xFF hex96[ [secret]]" ---- */
static bool raw_line(struct rp_rec *r, const char *s, const char *e, bool masked_dump, u32 line)
{
	const char *p = s;
	u32 seq, clk, len, fl, i, tl = (u32)strlen(TRC_SECRET_TAG);
	bool secret = false;
	memset(r, 0, sizeof *r);
	if ((u32)(e - s) >= tl && !memcmp(e - tl, TRC_SECRET_TAG, tl)) { secret = true; e -= tl; }
	if (!dec(&p, e, &seq) || p >= e || *p++ != ' ' || !dec(&p, e, &clk) || p >= e || *p++ != ' ') return false;
	if (sw(p, e, "up ")) { r->dir = 1; p += 3; }
	else if (sw(p, e, "down ")) { r->dir = 0; p += 5; }
	else return false;
	if (!dec(&p, e, &len) || p >= e || *p++ != ' ' || !hex0x(&p, e, &fl) || p >= e || *p++ != ' ') return false;
	if ((u32)(e - p) != 2u * RP_MSG) return false;
	for (i = 0; i < RP_MSG; i++) {
		if (hex_digit(p[2 * i]) < 0 || hex_digit(p[2 * i + 1]) < 0) return false;
		r->msg[i] = (u8)(hex_digit(p[2 * i]) << 4 | hex_digit(p[2 * i + 1]));
		r->known[i] = 0xff;
	}
	r->seq = seq;
	r->clock_s = clk;
	r->len = (u16)(len < 0xffffu ? len : 0xffffu);
	r->flags = (u8)fl;
	r->line = line;
	if (secret) r->flags |= OMIO_TRF_SECRET;
	if (secret && masked_dump) {
		u8 map[OMIO_TRACE_MSG];
		masked_unknown(r, map);
	}
	for (i = len < RP_MSG ? len : RP_MSG; i < RP_MSG; i++) r->known[i] = 0;   /* past the message: not part of it */
	return true;
}

/* insertion by seq (the input is nearly sorted: dumps in order) */
static u32 add(struct rp_rec *recs, u32 n, u32 cap, const struct rp_rec *r)
{
	u32 i = n;
	while (i && recs[i - 1u].seq > r->seq) i--;
	if (i && recs[i - 1u].seq == r->seq) return n;   /* a seq seen before: the first copy stays */
	if (n >= cap) return n;
	memmove(&recs[i + 1u], &recs[i], (n - i) * sizeof *recs);
	recs[i] = *r;
	return n + 1u;
}

s32 rp_parse(const char *buf, u32 len, struct rp_rec *recs, u32 cap, u32 *lines, u32 *unparsed, u32 *values_unparsed,
	     const char **format)
{
	const char *p = buf, *end = buf + len;
	struct txstate t;
	static struct rp_rec cur;
	u32 n = 0, ln = 0, bad = 0, vbad = 0, ntext = 0, nraw = 0;
	bool masked_dump = false, have_cur = false;
	memset(&t, 0, sizeof t);
	while (p < end) {
		const char *e = p, *s = p;
		while (e < end && *e != '\n') e++;
		p = e < end ? e + 1 : e;
		ln++;
		if (e > s && e[-1] == '\r') e--;
		if (sw(s, e, "# omci_trace:")) {
			masked_dump = find(s, e, "credentials MASKED") != NULL;
			continue;
		}
		if (e > s && s[0] == '#' && e - s > 1 && s[1] >= '0' && s[1] <= '9') {
			if (have_cur) { n = add(recs, n, cap, &cur); have_cur = false; }
			if (tx_header(&t, &cur, s, e, ln)) { have_cur = true; ntext++; t.r = &cur; }
			else bad++;
			continue;
		}
		if (sw(s, e, "      attr ")) {
			if (have_cur) tx_attr(&t, s, e, &vbad);
			continue;
		}
		if (e > s && s[0] >= '0' && s[0] <= '9') {
			struct rp_rec r;
			if (have_cur) { n = add(recs, n, cap, &cur); have_cur = false; }
			t.active = false;
			if (raw_line(&r, s, e, masked_dump, ln)) { n = add(recs, n, cap, &r); nraw++; }
			else bad++;
			continue;
		}
		/* anything else (comments, ===== banners, blank lines) ends the attribute lines of the record before it */
		if (have_cur && !(e > s && s[0] == ' ')) { n = add(recs, n, cap, &cur); have_cur = false; t.active = false; }
	}
	if (have_cur) n = add(recs, n, cap, &cur);
	*lines = ln;
	*unparsed = bad;
	*values_unparsed = vbad;
	*format = ntext && nraw ? "mixed" : ntext ? "text" : nraw ? "raw" : NULL;
	return (s32)n;
}
