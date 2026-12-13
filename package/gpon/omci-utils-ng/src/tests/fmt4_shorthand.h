/* SPDX-License-Identifier: GPL-2.0-only */
/*@ fmt4_shorthand.h — W1372 (W1334 §5.5, library format 4): THE TESTS' SHORTHAND for a device, shared by the test programs that
 * write persona documents by hand (src/omcid/test/omcid_test.c, src/profile/test/pf_test.c). A test writes a device's ENTRY
 * members and its MODEL members together in one object, as every test always wrote its devices; t_fmt4 lays the text out as
 * format 4 before the code under test reads it: a `devices` list's object becomes its entry (the entry keys, + "model": its
 * name) and a model of `models` ("id": its name + every other member); a profile document's `device` becomes `device` + `model`
 * beside it. A text already in format 4 (a device naming its `model`, a document with a `model` or a `models` member) and any
 * text that is no JSON object pass unchanged — the loader's own fence tests write the raw form. In place; the new length, or
 * -EFBIG. Header-only (static): each test program has its own copy and buffers. Test code only — nothing the unit runs reads
 * this form.
 * W1382 (W1334 §5.5: a model's identity is its `cells`): the shorthand writes a device's identity cells by the short members
 * a test always used — label_values {vendor_id, equipment_id, ont_version: a text in its option's grammar}, sw_images
 * [{image, version, committed, active, valid, product_code, image_hash}], omcc, tm_option — and t_split lays them into the
 * model's `cells` (256.1 / 257.1 / 256.2 / 7.I.1-6 / 257.2 / 256.4: an option text as {"text"}, one with an escape as its
 * decoded bytes {"hex"}); a member it cannot lay (label_values.sw_version, a value of the wrong kind) is passed as it is, for
 * the loader to refuse. A family's cells are written as the loader reads them. */
#ifndef FMT4_SHORTHAND_H
#define FMT4_SHORTHAND_H
#include "json/json.h"
#include "str/str.h"
#include "../src/common/omng_ident.h"
#include <errno.h>
#include <string.h>

#define T_FMT4_MAX (256u * 1024u)
static const char *const T_ENTRY_KEYS[] = { "name", "label", "oem", "evidence", "evidence_from", "match", "lines", "operators",
					    "provisional_in_force",   /*@ (W1443 PF) */
					    "fidelity",               /*@ (W1446 FL) */
					    "builds", "build_of", "build",   /*@ (W1462 FV2: a device's builds, a variant's base and build) */
					    "router_advice", NULL };
static inline bool t_entry_key(struct jv k)
{
	char key[40] = "";
	if (!jv_str(k, key, sizeof key))
		return false;
	for (u32 i = 0; T_ENTRY_KEYS[i]; i++)
		if (!strcmp(key, T_ENTRY_KEYS[i]))
			return true;
	return false;
}

static inline void t_put(strbuf *sb, struct jv v) { sb_putn(sb, v.p, v.n); }

static inline void t_hex(strbuf *sb, const u8 *b, u32 n)
{
	for (u32 i = 0; i < n; i++)
		sb_printf(sb, "%02x", b[i]);
}

/* an identity member of the shorthand -> its cells into c (each prefixed by a ','); false = not laid (passed as it is) */
static inline bool t_cells(const char *key, struct jv v, strbuf *c)
{
	static const struct { const char *k, *coord; u32 w; } LV[] = { { "vendor_id", "256.1", 4 }, { "equipment_id", "257.1", 20 },
									{ "ont_version", "256.2", 14 } };
	struct jit it;
	struct jv k, x, y;
	char t[100];
	s64 n;
	if (!strcmp(key, "omcc") || !strcmp(key, "tm_option")) {
		if (!jv_s64(v, &n) || jv_is(v, '"'))
			return false;
		sb_printf(c, ",\"%s\":{\"v\":%lld}", key[0] == 'o' ? "257.2" : "256.4", (long long)n);
		return true;
	}
	if (!strcmp(key, "label_values") && jv_is(v, '{')) {
		u32 at = c->len;
		(void)jit_start(v, &it);
		while (jit_next(&it, &k, &x)) {
			char kk[24] = "";
			u32 i;
			(void)jv_str(k, kk, sizeof kk);
			if (!strcmp(kk, "src"))
				continue;
			for (i = 0; i < 3 && strcmp(kk, LV[i].k); i++)
				;
			if (i == 3 || !jv_is(x, '"') || !jv_str(x, t, sizeof t)) {
				c->len = at;
				return false;
			}
			if (strchr(t, '\\')) {
				u8 b[20];
				memset(b, 0, sizeof b);
				(void)omng_ident_decode(t, b, LV[i].w);
				sb_printf(c, ",\"%s\":{\"hex\":\"", LV[i].coord);
				t_hex(c, b, LV[i].w);
				sb_puts(c, "\"}");
			} else {
				sb_printf(c, ",\"%s\":{\"text\":", LV[i].coord);
				t_put(c, x);
				sb_putc(c, '}');
			}
		}
		return true;
	}
	if (!strcmp(key, "sw_images") && jv_is(v, '[')) {
		static const char *const A[] = { NULL, "version", "committed", "active", "valid", "product_code", "image_hash" };
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			s64 img = 0;
			if (!jv_get(x, "image", &y) || !jv_s64(y, &img))
				return false;
			for (u32 a = 1; a <= 6; a++) {
				if (!jv_get(x, A[a], &y))
					continue;
				if (a >= 2 && a <= 4)
					sb_printf(c, ",\"7.%lld.%u\":{\"v\":%.*s}", (long long)img, a, (int)y.n, y.p);
				else
					sb_printf(c, ",\"7.%lld.%u\":{\"hex\":%.*s}", (long long)img, a, (int)y.n, y.p);
			}
		}
		return true;
	}
	return false;
}

/* one combined device object x -> its entry into e, its model into m (false: x names its model already, or has no name) */
static inline bool t_split(struct jv x, strbuf *e, strbuf *m)
{
	static char cb[16384];
	struct jit it;
	struct jv k, v, nm;
	strbuf cs;
	bool fe = true;
	if (!jv_is(x, '{') || jv_get(x, "model", &v) || !jv_get(x, "name", &nm))
		return false;
	sb_init(&cs, cb, sizeof cb);
	sb_putc(e, '{');
	sb_putc(m, '{');
	sb_puts(m, "\"id\":");
	t_put(m, nm);
	(void)jit_start(x, &it);
	while (jit_next(&it, &k, &v)) {
		bool ent = t_entry_key(k);
		strbuf *o = ent ? e : m;
		char key[24] = "";
		(void)jv_str(k, key, sizeof key);
		if (!ent && t_cells(key, v, &cs))
			continue;
		if (ent ? !fe : true)
			sb_putc(o, ',');
		if (ent)
			fe = false;
		t_put(o, k);
		sb_putc(o, ':');
		t_put(o, v);
	}
	sb_puts(e, fe ? "\"model\":" : ",\"model\":");
	t_put(e, nm);
	sb_putc(e, '}');
	if (cs.len)
		sb_printf(m, ",\"cells\":{%.*s}", (int)cs.len - 1, cb + 1);
	sb_putc(m, '}');
	return true;
}

static inline long t_fmt4(char *buf, u32 cap)
{
	static char out[T_FMT4_MAX], eb[T_FMT4_MAX], mb[T_FMT4_MAX];
	struct jv doc, k, v, x;
	struct jit it, di;
	strbuf sb, e, m;
	bool first = true, changed = false;
	size_t n = strlen(buf);
	if (!jv_strict(buf, (u32)n, 32, true, &doc) || !jv_is(doc, '{'))
		return (long)n;
	sb_init(&sb, out, sizeof out);
	sb_putc(&sb, '{');
	(void)jit_start(doc, &it);
	while (jit_next(&it, &k, &v)) {
		char key[16] = "";
		(void)jv_str(k, key, sizeof key);
		if (!first)
			sb_putc(&sb, ',');
		first = false;
		if (!strcmp(key, "devices") && jv_is(v, '[') && !jv_get(doc, "models", &x)) {
			bool fd = true;
			sb_init(&e, eb, sizeof eb);
			sb_init(&m, mb, sizeof mb);
			(void)jit_start(v, &di);
			while (jit_next(&di, NULL, &x)) {
				u32 el = e.len, ml = m.len;
				if (!fd)
					sb_putc(&e, ',');
				if (m.len)
					sb_putc(&m, ',');
				if (!t_split(x, &e, &m)) {
					e.len = el;   /* (an object the shorthand does not cover: as it is, no model) */
					m.len = ml;
					if (!fd)
						sb_putc(&e, ',');
					t_put(&e, x);
				}
				fd = false;
			}
			sb_printf(&sb, "\"devices\":[%.*s],\"models\":[%.*s]", (int)e.len, eb, (int)m.len, mb);
			changed = true;
		} else if (!strcmp(key, "device") && jv_is(v, '{') && !jv_get(doc, "model", &x)) {
			sb_init(&e, eb, sizeof eb);
			sb_init(&m, mb, sizeof mb);
			if (t_split(v, &e, &m)) {
				sb_printf(&sb, "\"device\":%.*s,\"model\":%.*s", (int)e.len, eb, (int)m.len, mb);
				changed = true;
			} else {
				t_put(&sb, k);
				sb_putc(&sb, ':');
				t_put(&sb, v);
			}
		} else {
			t_put(&sb, k);
			sb_putc(&sb, ':');
			t_put(&sb, v);
		}
	}
	sb_putc(&sb, '}');
	if (!changed)
		return (long)n;
	if (!sb_ok(&sb) || sb.len >= cap)
		return -EFBIG;
	memcpy(buf, out, sb.len);
	buf[sb.len] = 0;
	return (long)sb.len;
}
#endif
