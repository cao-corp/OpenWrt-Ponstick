/* SPDX-License-Identifier: GPL-2.0-only */
/*@ pf_test.c — unit tests of `omng profile`'s PURE part (pf_scan.c, pf_doc.c; pf.h). Host x86_64 + ASan/UBSan and MIPS under qemu.
 * Every check name starts with "pf:"; the mutation runner (test/pf_mutate.py) keys on them.
 *
 * The values are SYNTHETIC canaries (ZQ…, 192.0.2.x, locally administered MACs; never a real unit's value in any notation —
 * port_scoping/scripts/unit_identity_scan.py, W1433 part AU1). --library FILE (build/personas.json) and --persona-dir DIR (the templates):
 * the SHIPPED library and templates must pass the shapes with no needle — the control that keeps the shapes from refusing what
 * every unit ships. */
#include "pf.h"
#include "profile_fields.h"
#include "omng_prof_rows.h"
#include "omng_ident.h"      /* the identity grammar's renderer: a spelling the product writes (P1c) */
#include "../../../tests/fmt4_shorthand.h"   /* the tests' device shorthand laid out as format 4 */ /*@ W1372 */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__mips__)
#define SAY(fmt, ...) dprintf(2, fmt, ##__VA_ARGS__)
#else
#define SAY(fmt, ...) fprintf(stderr, fmt, ##__VA_ARGS__)
#endif

static int fails, checks;
static void expect(int cond, const char *name)
{
	checks++;
	if (!cond) {
		fails++;
		SAY("FAIL %s\n", name);
	}
}

/* ------------------------------------------------------------------------------------------------------------ the scan */
static struct pf_needles g_s;

/* this synthetic unit's values: the GPON serial, the PLOAM password (env notation), the LOID pair, a MAC, an address */
#define SERIAL "ZQTC6A97629B"
#define PW_ENV "0x5a 0x51 0x50 0x57 0x44 0x43 0x41 0x4e 0x41 0x52"   /* ZQPWDCANAR */
#define LOID "ZQLOIDCANARY77"
#define MAC "1a:2b:3c:4d:5f:0b"
static void unit_needles(void)
{
	pf_needles_init(&g_s);
	pf_needle_add(&g_s, "the GPON serial", PF_V_SERIAL, SERIAL);
	pf_needle_add(&g_s, "the PLOAM password", PF_V_SECRET, PW_ENV);
	pf_needle_add(&g_s, "the PLOAM password", PF_V_SECRET, "Secret99Pw");
	pf_needle_add(&g_s, "the LOID", PF_V_TEXT, LOID);
	pf_needle_add(&g_s, "the LOID password", PF_V_TEXT, "ab12");
	pf_needle_add(&g_s, "the PLOAM password", PF_V_SECRET, "0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30 0x30");
	pf_needle_add(&g_s, "the MAC address", PF_V_MAC, MAC);
	pf_needle_add(&g_s, "an address of this unit", PF_V_ADDR, "192.0.2.77");
}

/* a JSON document with one string in one field: does the scan refuse, naming that field? needle_hit: by a value of this unit
 * (not by a shape — a serial-shaped canary is caught by both, and a check of one notation must not pass on the other) */
static int hit_by(const char *json, const char *field, bool needle_hit)
{
	struct pf_hit h;
	bool clean = pf_scan_json(&g_s, json, (u32)strlen(json), &h);
	if (clean) return 0;
	if (field && strncmp(h.field, field, strlen(field))) {
		SAY("  (field %s, want %s: %s)\n", h.field, field, h.what);
		return 0;
	}
	if (needle_hit && !strstr(h.what, "this unit's own value")) {
		SAY("  (field %s: %s, want a value of this unit)\n", h.field, h.what);
		return 0;
	}
	return 1;
}

static int hit_in(const char *json, const char *field)
{
	return hit_by(json, field, false);
}

static int needle_in(const char *json, const char *field)
{
	return hit_by(json, field, true);
}

static void doc1(char *out, size_t cap, const char *path_obj_open, const char *value, const char *close)
{
	snprintf(out, cap, "{\"format\":3,\"device\":{\"name\":\"x_t\",%s\"%s\"%s}}", path_obj_open, value, close);
}

static void base64(const unsigned char *b, size_t n, char *out)
{
	static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	size_t o = 0;
	for (size_t i = 0; i < n; i += 3) {
		unsigned v = (unsigned)b[i] << 16 | (i + 1 < n ? (unsigned)b[i + 1] << 8 : 0) | (i + 2 < n ? b[i + 2] : 0);
		out[o++] = T[v >> 18 & 63];
		out[o++] = T[v >> 12 & 63];
		out[o++] = i + 1 < n ? T[v >> 6 & 63] : '=';
		out[o++] = i + 2 < n ? T[v & 63] : '=';
	}
	out[o] = 0;
}

static void t_scan(void)
{
	char d[2048], v[512];
	unit_needles();
	/* the skips: said, never searched */
	bool short_said = false, def_said = false;
	for (u32 i = 0; i < g_s.nsk; i++) {
		if (str_eq(g_s.sk[i].name, "the LOID password") && strstr(g_s.sk[i].why, "shorter")) short_said = true;
		if (str_eq(g_s.sk[i].name, "the PLOAM password") && strstr(g_s.sk[i].why, "default")) def_said = true;
	}
	expect(short_said, "pf:skip-short: a value under 6 characters is reported, not searched");
	expect(def_said, "pf:skip-default: the vendor default PLOAM password is reported, not searched");
	doc1(d, sizeof d, "\"label\":\"zz ", "ab12 here", "");
	expect(!hit_in(d, NULL), "pf:skip-short-not-searched: the short value does not refuse");
	doc1(d, sizeof d, "\"label\":", "x 0000000000 x", "");
	expect(!hit_in(d, NULL), "pf:skip-default-not-searched: ten '0' do not refuse");

	/* T5's privacy cases: each refuses and names the field */
	doc1(d, sizeof d, "\"label_values\":{\"equipment_id\":", SERIAL, "}");
	expect(needle_in(d, "device.label_values.equipment_id"), "pf:serial-in-equipment-id (TASKS_CLOSED #708)");
	doc1(d, sizeof d, "\"label_values\":{\"equipment_id\":", "zqtc6a97629b", "}");
	expect(needle_in(d, "device.label_values.equipment_id"), "pf:serial-any-case");
	doc1(d, sizeof d, "\"label\":", "box 6A97629B", "");
	expect(needle_in(d, "device.label"), "pf:serial-tail: the 8-hex tail alone");
	doc1(d, sizeof d, "\"mib_text\":", "256 0 ZQTC 1\\n257 0 x\\n6 0x0101 47 1 \\\"\\\\x5a\\\\x51\\\\x54\\\\x43\\\\x6a\\\\x97\\\\x62\\\\x9b\\\"\\n", "");
	expect(needle_in(d, "device.mib_text line 3"), "pf:serial-bytes-in-template-row: the 8 wire bytes as \\x escapes, line named");
	doc1(d, sizeof d, "\"classes\":[{\"class\":256,\"default\":", "0x5a 0x51 0x54 0x43 0x6a 0x97 0x62 0x9b", "}]");
	expect(needle_in(d, "device.classes[0].default"), "pf:serial-bytes-hex");
	for (int k = 0; k < 3; k++) {
		unsigned char raw[32];
		size_t n = 0;
		for (int j = 0; j < k; j++) raw[n++] = (unsigned char)('A' + j);
		memcpy(raw + n, SERIAL, 12);
		n += 12;
		raw[n++] = 'z';
		base64(raw, n, v);
		doc1(d, sizeof d, "\"test_readings\":[{\"type\":1,\"hex\":", v, "}]");
		char nm[96];
		snprintf(nm, sizeof nm, "pf:serial-base64-align-%d", k);
		expect(needle_in(d, "device.test_readings[0].hex"), nm);
	}
	/* the PLOAM password: as the text it decodes to, as hex of its ASCII, in a template line */
	doc1(d, sizeof d, "\"label\":", "x ZQPWDCANAR", "");
	expect(needle_in(d, "device.label"), "pf:ploam-text-of-env-notation");
	doc1(d, sizeof d, "\"mib_text\":", "a\\nb\\n65530 0 5a5150574443414e4152\\n", "");
	expect(needle_in(d, "device.mib_text line 3"), "pf:ploam-hex-of-ascii-in-template-line");
	doc1(d, sizeof d, "\"label\":", "secret99pw", "");
	expect(needle_in(d, "device.label"), "pf:ploam-typed-text-any-case");
	/* the LOID in the label, the LOID as base64 in a get value */
	doc1(d, sizeof d, "\"label\":", "My " LOID " box", "");
	expect(needle_in(d, "device.label"), "pf:loid-in-label");
	base64((const unsigned char *)LOID, strlen(LOID), v);
	doc1(d, sizeof d, "\"classes\":[{\"class\":65530,\"get\":", v, "}]");
	expect(needle_in(d, "device.classes[0].get"), "pf:loid-base64-in-get-value");
	/* the MAC in every notation, and its EUI-64 */
	static const char *const MACS[] = { "1A-2B-3C-4D-5F-0B", "1a2b.3c4d.5f0b", "1a2b3c4d5f0b", "\\\\x1a\\\\x2b\\\\x3c\\\\x4d\\\\x5f\\\\x0b",
					    "fe80::182b:3cff:fe4d:5f0b", "0x1A 0x2B 0x3C 0x4D 0x5F 0x0B" };
	for (u32 i = 0; i < ARRAY_LEN(MACS); i++) {
		char nm[96];
		doc1(d, sizeof d, "\"classes\":[{\"class\":134,\"default\":", MACS[i], "}]");
		snprintf(nm, sizeof nm, "pf:mac-notation-%u", i);
		expect(needle_in(d, "device.classes[0].default"), nm);
	}
	{	/* a MAC whose EUI-64 groups lose leading zeros as an IPv6 address (synthetic 02:00:00:…): the compressed text */
		pf_needles_init(&g_s);
		pf_needle_add(&g_s, "the MAC address", PF_V_MAC, "02:00:00:01:02:03");
		doc1(d, sizeof d, "\"label\":", "fe80::FF:FE01:203", "");
		expect(needle_in(d, "device.label"), "pf:mac-eui64-compressed");
		unit_needles();
	}
	{
		unsigned char m[6] = { 0x1a, 0x2b, 0x3c, 0x4d, 0x5f, 0x0b };
		base64(m, 6, v);
		doc1(d, sizeof d, "\"label\":", v, "");
		expect(needle_in(d, "device.label"), "pf:mac-base64");
	}
	doc1(d, sizeof d, "\"label\":", "at 192.0.2.77", "");
	expect(needle_in(d, "device.label"), "pf:address-text");
	/* a key holding a value; a number holding a value (the raw pass) */
	/*@ (W1334 part P1d: a hit in a key is named by its parent's path, never by the key's text) */
	snprintf(d, sizeof d, "{\"device\":{\"" LOID "\":1}}");
	{
		struct pf_hit kh;
		expect(hit_in(d, "the name of a member in device") && !pf_scan_json(&g_s, d, (u32)strlen(d), &kh) &&
		       !strstr(kh.field, LOID), "pf:value-in-a-key");
	}
	/* the refusal never carries the value */
	{
		struct pf_hit h;
		doc1(d, sizeof d, "\"label_values\":{\"equipment_id\":", SERIAL, "}");
		(void)pf_scan_json(&g_s, d, (u32)strlen(d), &h);
		expect(!strstr(h.field, "ZQTC") && !strstr(h.what, "ZQTC") && !strstr(h.what, "6A97629B") &&
		       strstr(h.what, "the GPON serial"), "pf:refusal-names-never-the-value");
	}

	/* the SHAPES: another unit's values */
	pf_needles_init(&g_s);
	doc1(d, sizeof d, "\"mib_text\":", "256 0 ALCL 1\\n6 0x0101 ALCLF8E5D6C2\\n", "");
	expect(hit_in(d, "device.mib_text line 2"), "pf:shape-serial-in-template");
	doc1(d, sizeof d, "\"label\":", "4142434c11223344", "");
	expect(hit_in(d, "device.label"), "pf:shape-serial-16hex");
	doc1(d, sizeof d, "\"classes\":[{\"class\":134,\"default\":", "02:1a:2b:3c:4d:5e", "}]");
	expect(hit_in(d, "device.classes[0].default"), "pf:shape-mac-colons");
	doc1(d, sizeof d, "\"label\":", "x 021a.2b3c.4d5e y", "");
	expect(hit_in(d, "device.label"), "pf:shape-mac-dots");
	doc1(d, sizeof d, "\"label\":", "a825eb123456", "");
	expect(hit_in(d, "device.label"), "pf:shape-mac-12hex");
	doc1(d, sizeof d, "\"classes\":[{\"class\":1,\"get\":", "QUJDREVGR0hJSktMTU5PUFFSU1RVVlc0NTY3", "}]");
	expect(hit_in(d, "device.classes[0].get"), "pf:shape-base64-run");
	doc1(d, sizeof d, "\"sw_images\":[{\"image\":0,\"version\":", "414c434c4638453544364332000000", "}]");
	expect(hit_in(d, "device.sw_images[0].version"), "pf:shape-serial-in-hex-bytes");
	/* a shape AFTER a NUL — the characters' text ends there, the bytes view reads on (its shapes too) */ /*@ W1433 part AU1 */
	doc1(d, sizeof d, "\"label\":", "a\\u0000 x 021a.2b3c.4d5e", "");
	expect(hit_in(d, "device.label"), "pf:shape-after-nul-mac");
	doc1(d, sizeof d, "\"mib_text\":", "256 0 ALCL 1\\u0000\\n6 0x0101 ALCLF8E5D6C2\\n", "");
	expect(hit_in(d, "device.mib_text line 2"), "pf:shape-after-nul-serial-in-template");
	/* controls: what the shapes must take */
	static const char *const OK[] = { "3FE49165BDAA", "0x0000000000000000", "Huawei MA5671A (its own firmware)",
					  "src/presets/persona/fgw6", "01:00:5e:00:00:01", "3346453439313635424441410000",
					  "3NTRGW1330r020", "V8R017C00S201", "GR141IG", "the answers of the Huawei stack 0x86",
					  "deadbeefdeadbeefdeadbeef" };
	for (u32 i = 0; i < ARRAY_LEN(OK); i++) {
		char nm[96];
		doc1(d, sizeof d, "\"label\":", OK[i], "");
		snprintf(nm, sizeof nm, "pf:shape-control-%u", i);
		expect(!hit_in(d, NULL), nm);
	}
	snprintf(d, sizeof d, "{\"based_on\":{\"key\":\"4142434c11223344\"}}");
	expect(!hit_in(d, NULL), "pf:shape-digest-exempt: based_on.key (omcid's digest) is no serial");
}

/* the shipped library and templates: no shape anywhere (the control the shapes are tuned against) */
static char *slurp(const char *p, size_t *n)
{
	FILE *f = fopen(p, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long l = ftell(f);
	fseek(f, 0, SEEK_SET);
	char *b = malloc((size_t)l + 1);
	if (b && fread(b, 1, (size_t)l, f) != (size_t)l) {
		free(b);
		b = NULL;
	}
	fclose(f);
	if (b) b[l] = 0;
	*n = (size_t)l;
	return b;
}

static void t_shipped(const char *lib, const char *pdir)
{
	size_t n = 0;
	struct pf_hit h;
	pf_needles_init(&g_s);
	char *t = lib ? slurp(lib, &n) : NULL;
	if (lib) {
		expect(t != NULL, "pf:shipped-library-read");
		if (t) {
			bool clean = pf_scan_json(&g_s, t, (u32)n, &h);
			if (!clean) SAY("  (shipped library: %s holds %s)\n", h.field, h.what);
			expect(clean, "pf:shipped-library-clean: no shape in build/personas.json");
			/*@ W1320: since W1297 / W1303 an OEM's own ME tables (the G-010G-R's CamelCase ME names, the shapes' hardest
			 * control) are documents of their own beside the index — oem_tables/<sha256>.json, named by its "oem_tables"
			 * array: the shipped library is the index AND every document it names, each read and scanned */
			const char *ix = strstr(t, "\"oem_tables\":[");
			const char *end = ix ? strchr(ix, ']') : NULL;
			const char *sl = strrchr(lib, '/');
			int dl = sl ? (int)(sl - lib + 1) : 0;
			u32 named = 0, read = 0;
			for (const char *q = ix; q && end && (q = strstr(q, "\"sha256\":\"")) && q < end; q += 10) {
				char p[700], sha[65];
				size_t tn = 0;
				named++;
				if (strspn(q + 10, "0123456789abcdef") != 64) continue;
				memcpy(sha, q + 10, 64);
				sha[64] = 0;
				snprintf(p, sizeof p, "%.*soem_tables/%s.json", dl, lib, sha);
				char *tt = slurp(p, &tn);
				if (!tt) continue;
				read++;
				bool tc = pf_scan_json(&g_s, tt, (u32)tn, &h);
				if (!tc) SAY("  (shipped OEM table %s: %s holds %s)\n", sha, h.field, h.what);
				expect(tc, "pf:shipped-library-clean-oem: no shape in an OEM table document (oem_tables/<sha256>.json)");
				free(tt);
			}
			expect(named >= 1 && read == named, "pf:shipped-oem-tables-read: every OEM table document the index names");
		}
		free(t);
	}
	DIR *d = pdir ? opendir(pdir) : NULL;
	u32 k = 0;
	if (d) {
		struct dirent *e;
		while ((e = readdir(d))) {
			char p[600];
			if (!strstr(e->d_name, ".ini")) continue;
			snprintf(p, sizeof p, "%s/%s", pdir, e->d_name);
			t = slurp(p, &n);
			if (!t) continue;
			k++;
			bool clean = pf_scan_file(&g_s, t, (u32)n, &h);   /* (`scan FILE`'s one reading) */
			if (!clean) SAY("  (shipped template %s: %s holds %s)\n", e->d_name, h.field, h.what);
			expect(clean, "pf:shipped-template-clean");
			free(t);
		}
		closedir(d);
	}
	if (pdir) expect(k >= 2, "pf:shipped-templates-read");
}

/* ------------------------------------------------------------------------------------------------------ the spellings (P1c) */
/* A CREDENTIAL IS KNOWN BY ITS BYTES. Each cloning credential this synthetic unit holds, learned as profile.c
 * learns it (the env's notations, the configuration's text), spelled in each notation an export's text can carry — the identity
 * grammar (\xHH either case, \0 padding, omng_ident_render), JSON's escapes (\uXXXX, \" \\), a mix of both, hex of its bytes
 * (contiguous, with one separator, with 0x) — at each place of an export an owner's or a model's text stands: every case must
 * refuse, naming the place and the credential (never by a shape). PF_P1C_TABLE=1 prints the table (part P1c.md). */ /*@ W1334 part P1c */
#define P1C_SERIAL "ZQTC6A97629B"
static const u8 P1C_SERIAL_WIRE[] = { 'Z', 'Q', 'T', 'C', 0x6a, 0x97, 0x62, 0x9b };
#define P1C_PW_ENV "0x5a 0x51 0x22 0x50 0x5c 0x57 0x20 0x37 0x6b"   /* the env's notation of ZQ"P\W 7k: a quote, a backslash, a blank */
#define P1C_LOID "ZQ LOIDBETA72"                                     /* the second reader's case (L_G1bP carriers2b.py) */
#define P1C_LPWD "ZQLPWD8811"
static const u8 P1C_A0[] = { 'Z', 'Q', 0xe9, 'A', '0', 'S', 'N', '7', '7', '8', '8' };   /* EEPROM bytes */ /*@ W1334 part M7 */
static struct pf_needles g_p1c;

static void p1c_needles(void)
{
	char a0[sizeof P1C_A0 + 1];
	pf_needles_init(&g_p1c);
	memcpy(a0, P1C_A0, sizeof P1C_A0);
	a0[sizeof P1C_A0] = 0;
	pf_needle_add(&g_p1c, "the GPON serial", PF_V_SERIAL, P1C_SERIAL);
	pf_needle_add(&g_p1c, "the PLOAM password", PF_V_SECRET, P1C_PW_ENV);
	pf_needle_add(&g_p1c, "the LOID", PF_V_TEXT, P1C_LOID);
	pf_needle_add(&g_p1c, "the LOID password", PF_V_TEXT, P1C_LPWD);
	pf_needle_add(&g_p1c, "the EEPROM's serial number (A0h)", PF_V_TEXT, a0);
}

struct p1c_cred { const char *id, *name; const u8 *b; u32 n; };
static const struct p1c_cred P1C_CREDS[] = {
	{ "serial", "the GPON serial", (const u8 *)P1C_SERIAL, 12 },
	{ "serial-wire", "the GPON serial", P1C_SERIAL_WIRE, sizeof P1C_SERIAL_WIRE },
	{ "ploam", "the PLOAM password", (const u8 *)"ZQ\"P\\W 7k", 9 },
	{ "loid", "the LOID", (const u8 *)P1C_LOID, 13 },
	{ "lpwd", "the LOID password", (const u8 *)P1C_LPWD, 10 },
	{ "a0", "the EEPROM's serial number (A0h)", P1C_A0, sizeof P1C_A0 },
};

/* a spelling: the text the member holds once JSON is decoded (`t`), and how the JSON writes that text (`j`: 0 plainly, 1 every
 * character as \u00XX, 2 the first character as \u00XX) */
enum { SP_LIT, SP_ID_LO, SP_ID_UP, SP_ID_ONE, SP_ID_PAD, SP_ID_RENDER, SP_JU_ALL, SP_JU_ONE, SP_MIX, SP_HEX_LO, SP_HEX_UP,
       SP_HEX_SP, SP_HEX_COLON, SP_HEX_DASH, SP_HEX_0X_SP, SP_HEX_0X_ONE, SP_HEX_0X_COLON, SP__N };
static const char *const SP_NAME[SP__N] = { "literal", "ident \\xhh", "ident \\xHH", "ident one \\x", "ident \\0 pad",
					   "ident render", "json \\u all", "json \\u one", "json+ident mix", "hex", "HEX",
					   "hex blank", "hex colon", "hex dash", "0x blank", "0x once", "0x colon" };

static u32 spell(int sp, const struct p1c_cred *c, char *t, int *j)
{
	static const char hx[] = "0123456789abcdef", HX[] = "0123456789ABCDEF";
	u32 o = 0;
	*j = 0;
	switch (sp) {
	case SP_LIT: case SP_JU_ALL: case SP_JU_ONE:
		memcpy(t, c->b, c->n);
		o = c->n;
		*j = sp == SP_JU_ALL ? 1 : sp == SP_JU_ONE ? 2 : 0;
		break;
	case SP_ID_LO: case SP_ID_UP:
		for (u32 i = 0; i < c->n; i++) {
			const char *h = sp == SP_ID_UP ? HX : hx;
			t[o++] = '\\'; t[o++] = 'x'; t[o++] = h[c->b[i] >> 4]; t[o++] = h[c->b[i] & 15];
		}
		break;
	case SP_ID_ONE:
		o = (u32)sprintf(t, "\\x%02x", c->b[0]);
		memcpy(t + o, c->b + 1, c->n - 1);
		o += c->n - 1;
		break;
	case SP_ID_PAD:
		o = omng_ident_render(c->b, c->n, t);
		memcpy(t + o, "\\0\\0\\0", 6);
		o += 6;
		break;
	case SP_ID_RENDER:
		o = omng_ident_render(c->b, c->n, t);
		break;
	case SP_MIX:
		/* the first byte as an identity escape whose backslash JSON escapes too (\x5a), the rest rendered */
		o = (u32)sprintf(t, "\\x%02x", c->b[0]);
		o += omng_ident_render(c->b + 1, c->n - 1, t + o);
		*j = 2;
		break;
	default: {
		/* hex of the bytes */
		const char *h = sp == SP_HEX_UP ? HX : hx;
		const char *sep = sp == SP_HEX_SP || sp == SP_HEX_0X_SP ? " " : sp == SP_HEX_COLON || sp == SP_HEX_0X_COLON ? ":" :
				  sp == SP_HEX_DASH ? "-" : "";
		bool ox = sp == SP_HEX_0X_SP || sp == SP_HEX_0X_COLON;
		if (sp == SP_HEX_0X_ONE) { t[o++] = '0'; t[o++] = 'x'; }
		for (u32 i = 0; i < c->n; i++) {
			if (i && *sep) t[o++] = *sep;
			if (ox) { t[o++] = '0'; t[o++] = 'x'; }
			t[o++] = h[c->b[i] >> 4];
			t[o++] = h[c->b[i] & 15];
		}
	}
	}
	t[o] = 0;
	return o;
}

/* JSON string body of t[0..n): mode 0 escapes what JSON must (a byte 0x80-0xff as the character U+00XX, UTF-8: the writer's
 * convention for bytes, src/sfp_i2c/sfp_daemon.c json_esc), 1 every character as \u00XX, 2 the first one, 3 a TEXT (UTF-8 kept:
 * a JSON document carried in a string) */
static u32 jbody(char *o, const char *t, u32 n, int mode)
{
	u32 k = 0;
	for (u32 i = 0; i < n; i++) {
		u8 c = (u8)t[i];
		if (mode == 1 || (mode == 2 && i == 0) || c < 0x20) k += (u32)sprintf(o + k, "\\u%04x", c);
		else if (c == '"' || c == '\\') { o[k++] = '\\'; o[k++] = (char)c; }
		else if (c >= 0x80 && mode != 3) { o[k++] = (char)(0xc0 | c >> 6); o[k++] = (char)(0x80 | (c & 0x3f)); }
		else o[k++] = (char)c;
	}
	o[k] = 0;
	return k;
}

/* the places of an export (library format 4) where an owner's or a model's text stands, and the field the refusal must name */
enum { PL_CELL_TEXT, PL_CELL_HEX, PL_CELL_WORDS, PL_CELL_INFERRED, PL_TO, PL_FROM, PL_ROW, PL_LABEL, PL_BLABEL, PL_NOTE,
       PL_FAMILY, PL_OPERATOR, PL_ENTRY, PL_MIBTEXT, PL_ROWS, PL__N };
static const char *const PL_FIELD[PL__N] = { "model.cells.257.1.text", "model.cells.7.0.5.hex", "model.cells.256.2.words",
					     "model.cells.256.1.inferred", "changes[0].to", "changes[0].from", "changes[1].row",
					     "device.label", "based_on.label", "device.about", "model.family", "line.operator",
					     "device.router_advice", "model.mib_text line 2", "model.mib_rows_text" };

static void p1c_doc(char *d, size_t cap, int pl, const char *v)
{
#define P1C_V(p, dflt) (pl == (p) ? v : (dflt))
	char rows[3072], rb[4096], mt[3072];
	if (pl == PL_ROWS) {
		snprintf(rows, sizeof rows, "{\"format\":\"model-instances-1\",\"id\":\"x_t\",\"texts\":{\"provisional\":\"2 0\\n65530 0 %s\\n\"}}",
			 v);
	} else {
		snprintf(rows, sizeof rows, "{\"format\":\"model-instances-1\",\"id\":\"x_t\",\"texts\":{\"provisional\":\"2 0\\n\"}}");
	}
	jbody(rb, rows, (u32)strlen(rows), 3);
	snprintf(mt, sizeof mt, "256 0 PTIN 1\\n65530 0 %s\\n", pl == PL_MIBTEXT ? v : "0x00");
	snprintf(d, cap,
		 "{\"format\":4,\"kind\":\"export\",\"made_with\":\"r684-test\",\"device\":{\"name\":\"x_t\",\"label\":\"%s\","
		 "\"router_advice\":\"%s\",\"about\":\"%s\",\"model\":\"x_t\",\"evidence\":\"provisional\"},"
		 "\"model\":{\"id\":\"x_t\",\"family\":\"%s\",\"cells\":{\"257.1\":{\"text\":\"%s\"},\"7.0.5\":{\"hex\":\"%s\"},"
		 "\"256.2\":{\"text\":\"V1.0\",\"words\":\"%s\"},\"256.1\":{\"text\":\"PTIN\",\"inferred\":\"%s\"}},"
		 "\"mib_text\":\"%s\",\"mib_rows_text\":\"%s\"},"
		 "\"based_on\":{\"name\":\"fgw6\",\"key\":null,\"label\":\"%s\"},"
		 "\"changes\":[{\"field\":\"257.1\",\"from\":\"%s\",\"to\":\"%s\"},{\"field\":\"policy\",\"row\":\"%s\"}],"
		 "\"line\":{\"operator\":\"%s\",\"country\":\"PT\",\"olt\":null},\"verdict\":{\"o5\":true}}",
		 P1C_V(PL_LABEL, "A box"), P1C_V(PL_ENTRY, "bridge"), P1C_V(PL_NOTE, "made by hand"), P1C_V(PL_FAMILY, "ptin"),
		 P1C_V(PL_CELL_TEXT, "GR141IG"), P1C_V(PL_CELL_HEX, "3352475730"), P1C_V(PL_CELL_WORDS, "the box's own words"),
		 P1C_V(PL_CELL_INFERRED, "taken to be the maker's code"), mt, rb, P1C_V(PL_BLABEL, "MEO FGW6"),
		 P1C_V(PL_FROM, "GR141IG"), P1C_V(PL_TO, "GR241AG"), P1C_V(PL_ROW, "iop_mask=1"), P1C_V(PL_OPERATOR, "MEO"));
#undef P1C_V
}

/* one case: 1 refused naming the place and the credential, 2 refused but not by name (another field, a shape), 0 not seen */
static int p1c_case(int cr, int sp, int pl)
{
	char t[512], body[2048], d[16384];
	int j;
	const struct p1c_cred *c = &P1C_CREDS[cr];
	u32 n = spell(sp, c, t, &j);
	jbody(body, t, n, j);
	p1c_doc(d, sizeof d, pl, body);
	struct pf_hit h;
	if (pf_scan_json(&g_p1c, d, (u32)strlen(d), &h)) return 0;
	return !strncmp(h.field, PL_FIELD[pl], strlen(PL_FIELD[pl])) && strstr(h.what, "this unit's own value") &&
	       strstr(h.what, c->name) ? 1 : 2;
}

/* the template's spellings (omng_mibtok.h): tmpl \s = every blank as \s, a backslash and a byte no text holds as \xHH, the rest
 * as it is; tmpl mix = the first byte as \xHH, then as tmpl \s, then \0 padding; tmpl quoted = tmpl \s inside "…" (its quote as
 * \x22: the quote would end the token). Only \s is the template's alone: a credential without a blank spells the same bytes as
 * the other grammars do */
enum { TP_S, TP_MIX, TP_QUOTED, TP__N };
static const char *const TP_NAME[TP__N] = { "tmpl \\s", "tmpl mix", "tmpl quoted" };

static u32 tspell(int sp, const struct p1c_cred *c, char *t)
{
	u32 o = 0, i = 0;
	if (sp == TP_QUOTED) t[o++] = '"';
	if (sp == TP_MIX) o += (u32)sprintf(t + o, "\\x%02X", c->b[i++]);
	for (; i < c->n; i++) {
		u8 b = c->b[i];
		if (b == ' ') { t[o++] = '\\'; t[o++] = 's'; }
		else if (b == '\\' || b < 0x20 || b > 0x7e || (sp == TP_QUOTED && b == '"')) o += (u32)sprintf(t + o, "\\x%02x", b);
		else t[o++] = (char)b;
	}
	if (sp == TP_MIX) { memcpy(t + o, "\\0\\0", 4); o += 4; }
	if (sp == TP_QUOTED) t[o++] = '"';
	t[o] = 0;
	return o;
}

/* a scan's verdict on one planted credential: 1 refused naming the field (prefix) and the credential, 2 refused otherwise, 0 not */
static int p1c_hit(bool clean, const struct pf_hit *h, const char *field, const struct p1c_cred *c)
{
	if (clean) return 0;
	return !strncmp(h->field, field, strlen(field)) && strstr(h->what, "this unit's own value") && strstr(h->what, c->name) ? 1 : 2;
}

static void t_p1c(void)
{
	char d[16384], nm[160];
	struct pf_hit h;
	bool table = getenv("PF_P1C_TABLE") != NULL;
	u32 seen = 0, named = 0, all = 0;
	p1c_needles();
	/* the control: the document with no value planted is clean (else every case below measures nothing) */
	p1c_doc(d, sizeof d, PL__N, "");
	expect(pf_scan_json(&g_p1c, d, (u32)strlen(d), &h), "pf:p1c-control: the export with no credential planted is clean");
	for (int cr = 0; cr < (int)ARRAY_LEN(P1C_CREDS); cr++)
		for (int sp = 0; sp < SP__N; sp++)
			for (int pl = 0; pl < PL__N; pl++) {
				int r = p1c_case(cr, sp, pl);
				all++;
				seen += r != 0;
				named += r == 1;
				snprintf(nm, sizeof nm, "pf:p1c-%s-%s-%s", P1C_CREDS[cr].id, SP_NAME[sp], PL_FIELD[pl]);
				for (char *q = nm; *q; q++)
					if (*q == ' ' || *q == '\\') *q = '_';
				expect(r == 1, nm);
				if (table) SAY("P1C %s|%s|%s|%s\n", P1C_CREDS[cr].id, SP_NAME[sp], PL_FIELD[pl],
					       r == 1 ? "seen" : r == 2 ? "seen-unnamed" : "NOT SEEN");
			}
	SAY("pf_test: P1c %u cases (credential x spelling x place): %u seen, %u of them naming the place, %u not seen\n", all, seen,
	    named, all - seen);
	/* THE TEMPLATE GRAMMAR (omng_mibtok.h, the loader's own decoder): each credential in the template's spellings at every place a
	 * template's text stands — the model's mib_text, a rows document's text, a template FILE (`scan FILE` of a .ini) */
	seen = named = all = 0;
	for (int cr = 0; cr < (int)ARRAY_LEN(P1C_CREDS); cr++)
		for (int sp = 0; sp < TP__N; sp++)
			for (int pl = 0; pl < 3; pl++) {
				char t[512], body[2048];
				u32 n = tspell(sp, &P1C_CREDS[cr], t);
				int r;
				if (pl < 2) {
					jbody(body, t, n, 0);
					p1c_doc(d, sizeof d, pl ? PL_ROWS : PL_MIBTEXT, body);
					r = p1c_hit(pf_scan_json(&g_p1c, d, (u32)strlen(d), &h), &h, pl ? PL_FIELD[PL_ROWS] : PL_FIELD[PL_MIBTEXT],
						    &P1C_CREDS[cr]);
				} else {
					snprintf(d, sizeof d, "256 0 PTIN 1\n65530 0 %s\n", t);
					r = p1c_hit(pf_scan_text(&g_p1c, "tmpl.ini", d, (u32)strlen(d), &h), &h, "tmpl.ini line 2", &P1C_CREDS[cr]);
				}
				const char *where = pl == 2 ? "a_template_file" : PL_FIELD[pl ? PL_ROWS : PL_MIBTEXT];
				all++;
				seen += r != 0;
				named += r == 1;
				snprintf(nm, sizeof nm, "pf:p1c-%s-%s-%s", P1C_CREDS[cr].id, TP_NAME[sp], where);
				for (char *q = nm; *q; q++)
					if (*q == ' ' || *q == '\\') *q = '_';
				expect(r == 1, nm);
				if (table) SAY("P1C %s|%s|%s|%s\n", P1C_CREDS[cr].id, TP_NAME[sp], where,
					       r == 1 ? "seen" : r == 2 ? "seen-unnamed" : "NOT SEEN");
			}
	SAY("pf_test: P1c template grammar %u cases (credential x spelling x place): %u seen, %u of them naming the place, %u not "
	    "seen\n", all, seen, named, all - seen);
	/* fail closed: a text the scan cannot read whole (a NUL beside a character above U+00FF: jv_str's text ends at the NUL,
	 * jv_bytes reads no such string) refuses, whatever follows the NUL (here the LOID password, its first letter escaped) */
	snprintf(d, sizeof d, "{\"device\":{\"label\":\"a\\u0000\\u0100\\u005aQLPWD8811\"}}");
	expect(!pf_scan_json(&g_p1c, d, (u32)strlen(d), &h) && str_eq(h.field, "device.label") && strstr(h.what, "cannot be read"),
	       "pf:p1c-unreadable-refused: a NUL beside a character above U+00FF refuses (no text left unread)");
}

/* THE ORDINARY-WORD RULE (pf_scan.c): a value of ordinary text's shape is a whole token of its exact bytes in a model's text,
 * and anywhere, any case, in a member only the owner writes; its hex and its identity spellings are searched as for any value */
static void t_p1c_word(void)
{
	char d[16384], v[256];
	struct pf_hit h;
	struct pf_needles *s = &g_p1c;
	pf_needles_init(s);
	pf_needle_add(s, "the LOID", PF_V_TEXT, "Default");
	pf_needle_add(s, "the LOID password", PF_V_TEXT, "1234567890");
	static const struct { int pl; const char *v; bool refused; const char *name; } C[] = {
		{ PL_CELL_WORDS, "the default answer", false, "pf:p1c-word-model-other-case-clean" },
		{ PL_CELL_WORDS, "the DefaultRoute answer", false, "pf:p1c-word-model-inside-a-word-clean" },
		{ PL_CELL_WORDS, "the Default answer", true, "pf:p1c-word-model-token-refused" },
		{ PL_MIBTEXT, "0x1234567890ab", false, "pf:p1c-word-model-digits-inside-a-number-clean" },
		{ PL_MIBTEXT, "1234567890", true, "pf:p1c-word-model-digits-token-refused" },
		{ PL_CELL_TEXT, "\\\\x31\\\\x3234567890", true, "pf:p1c-word-model-identity-spelling-refused" },
		{ PL_CELL_HEX, "31323334353637383930", true, "pf:p1c-word-model-hex-refused" },
		{ PL_TO, "MyDefaultBox", true, "pf:p1c-word-owner-inside-a-word-refused" },
		{ PL_TO, "default", true, "pf:p1c-word-owner-any-case-refused" },
		{ PL_LABEL, "box1234567890", true, "pf:p1c-word-owner-label-refused" },
		{ PL_ROW, "iop_mask=1234567890", true, "pf:p1c-word-owner-row-refused" },
	};
	for (u32 i = 0; i < ARRAY_LEN(C); i++) {
		snprintf(v, sizeof v, "%s", C[i].v);
		p1c_doc(d, sizeof d, C[i].pl, v);
		bool clean = pf_scan_json(s, d, (u32)strlen(d), &h);
		bool ok = C[i].refused ? !clean && !strncmp(h.field, PL_FIELD[C[i].pl], strlen(PL_FIELD[C[i].pl])) &&
					 strstr(h.what, "this unit's own value")
				       : clean;
		if (!ok) SAY("  (%s: %s %s)\n", C[i].name, clean ? "clean" : h.field, clean ? "" : h.what);
		expect(ok, C[i].name);
	}
	/*@ a JSON array's numbers are no hex notation: a rows document's consecutive ids 31..38 are not "12345678" (P1c §P1c.9: the
	 * squeeze once joined them through the ',', refusing 3 shipped exports for that value) — and its real hex spellings stay seen */
	pf_needle_add(s, "the PLOAM password", PF_V_TEXT, "12345678");
	snprintf(d, sizeof d, "{\"model\":{\"mib_rows_text\":\"{\\\"instances\\\":{\\\"rows\\\":[{\\\"class\\\":262,"
		 "\\\"ids\\\":[30,31,32,33,34,35,36,37,38,39]}]}}\"}}");
	expect(pf_scan_json(s, d, (u32)strlen(d), &h), "pf:p1c-word-ids-array-clean: a JSON array of numbers is no hex notation");
	snprintf(d, sizeof d, "{\"model\":{\"mib_text\":\"65530 0 0x31 0x32 0x33 0x34 0x35 0x36 0x37 0x38\\n\"}}");
	expect(!pf_scan_json(s, d, (u32)strlen(d), &h) && strstr(h.what, "the PLOAM password"),
	       "pf:p1c-word-hex-blank-still-refused: its hex with blanks and 0x is still seen");
	/* the advice says what the owner can do: in a model's text the word may be the model's own */
	p1c_doc(d, sizeof d, PL_CELL_WORDS, "the Default answer");
	expect(!pf_scan_json(s, d, (u32)strlen(d), &h) && h.advice && strstr(h.advice, "model's own word"),
	       "pf:p1c-word-advice-model: a word in a model's text says the model's own text may hold it");
	p1c_doc(d, sizeof d, PL_TO, "MyDefaultBox");
	expect(!pf_scan_json(s, d, (u32)strlen(d), &h) && h.advice && !strstr(h.advice, "model's own") &&
	       strstr(h.advice, "change that value"), "pf:p1c-word-advice-owner: in the owner's member: change that value");
}

/* ------------------------------------------------------------------------------------------- the second reader's cases (P1d) */
/* the scan reads a template EXACTLY as omcid's loader does (omng_mibtok.h: its lines, its '#' cut, its tokenizer —
 * a quoted token ends at its quote —, its decoder; a token the decoder refuses refuses the member), gives every text not walked
 * as a JSON document its JSON-ESCAPE VIEW (lib/json's reader, again until nothing changes), knows a needle holding a byte 0x80-0xff
 * in UTF-8, names a hit in a KEY by its parent's path (never the key's text), and refuses a document nested past 32. Each case of
 * the second reader (L_P1cP, its VERDICT) is a check here; with them the classes they stand for (P1d.md). Synthetic values */ /*@ W1334 part P1d */
#define P1D_LOID "ZQ LOID 4471 WXYZ"
#define P1D_PW "Zq\"7#p\\W2m"

/* one verdict: 1 refused naming the place (prefix) by this unit's value `name`, 2 refused otherwise (another field, unreadable),
 * 0 clean */
static int p1d_verdict(bool clean, const struct pf_hit *h, const char *field, const char *name)
{
	if (clean) return 0;
	return !strncmp(h->field, field, strlen(field)) && strstr(h->what, "this unit's own value") && strstr(h->what, name) ? 1 : 2;
}

static int p1d_json(const struct pf_needles *s, const char *d, const char *field, const char *name, struct pf_hit *h)
{
	return p1d_verdict(pf_scan_file(s, d, (u32)strlen(d), h), h, field, name);
}

/* an export holding the template line `line` (its text, before JSON) as mib_text (pl 0), as the rows document's text (pl 1); or
 * the template FILE (pl 2) */
static int p1d_tmpl_case(const struct pf_needles *s, int pl, const char *line, const char *name, struct pf_hit *h)
{
	static char d[16384], body[8192], rows[8192], rb[16384];
	char t[4096];
	snprintf(t, sizeof t, "256 0 HWTC\n%s\n", line);
	if (pl == 2) return p1d_verdict(pf_scan_file(s, t, (u32)strlen(t), h), h, "the file line 2", name);
	jbody(body, t, (u32)strlen(t), 3);
	if (pl == 0) {
		snprintf(d, sizeof d, "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_t\",\"label\":\"T\"},"
			 "\"model\":{\"mib_text\":\"%s\"}}", body);
		return p1d_json(s, d, "model.mib_text line 2", name, h);
	}
	snprintf(rows, sizeof rows, "{\"format\":\"model-instances-1\",\"id\":\"t\",\"texts\":{\"provisional\":\"%s\"},"
		 "\"instances\":{\"rows\":[]}}", body);
	jbody(rb, rows, (u32)strlen(rows), 3);
	snprintf(d, sizeof d, "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_t\"},\"model\":{\"mib_rows_text\":\"%s\"}}", rb);
	return p1d_json(s, d, "model.mib_rows_text", name, h);   /* (the outer string first: a value its text shows is named there) */
}

static void p1d_name(char *nm, size_t cap, const char *fmt, const char *a, const char *b, const char *c)
{
	snprintf(nm, cap, fmt, a, b, c);
	for (char *q = nm; *q; q++)
		if (*q == ' ' || *q == '\\') *q = '_';
}

static void t_p1d(void)
{
	static char d[65536], v[16384], w[16384];
	char nm[200], loid_s[64];
	struct pf_hit h;
	struct pf_needles *s = &g_p1c;
	bool table = getenv("PF_P1C_TABLE") != NULL;
	/* the second reader's unit: its LOID, its PLOAM password (a quote, a '#', a backslash), and its A0h serial */
	pf_needles_init(s);
	pf_needle_add(s, "the LOID", PF_V_TEXT, P1D_LOID);
	pf_needle_add(s, "the PLOAM password", PF_V_SECRET, P1D_PW);
	{
		char a0[16];
		snprintf(a0, sizeof a0, "ZQ%cSER4471", 0xe9);
		pf_needle_add(s, "the EEPROM's serial number (A0h)", PF_V_TEXT, a0);
	}
	snprintf(loid_s, sizeof loid_s, "ZQ\\sLOID\\s4471\\sWXYZ");   /* the template's spelling: only \s decodes a blank */
	/* BLOCKER 1 — the template view: the reader's cases (cases_a.py), each an export a product reader reads the LOID back from */
	char a250[251], a260[261];
	memset(a250, 'A', 250);
	a250[250] = 0;
	memset(a260, 'A', 260);
	a260[260] = 0;
	static const struct { const char *name; int pl; const char *pre, *post; int run; int want; } A1[] = {
		{ "pf:p1d-a1-quote-glued-long", 0, "65530 0 '", "'", 250, 1 },
		{ "pf:p1d-a1-hash-badesc", 0, "65530 0 ", "#\\q", 0, 1 },
		{ "pf:p1d-a1-hash-long", 0, "65530 0 ", "#", 260, 1 },
		{ "pf:p1d-a1-quote-badesc", 0, "65530 0 \"", "\"\\q", 0, 2 },   /* (the loader refuses it at \q: unreadable or by the value) */
		{ "pf:p1d-a1-rows-hash-badesc", 1, "65530 0 ", "#\\q", 0, 1 },
		{ "pf:p1d-a1-file-hash-badesc", 2, "65530 0 ", "#\\q", 0, 1 },
		{ "pf:p1d-a1-file-quote-glued", 2, "65530 0 '", "'", 250, 1 },
	};
	for (u32 i = 0; i < ARRAY_LEN(A1); i++) {
		snprintf(v, sizeof v, "%s%s%s%s", A1[i].pre, loid_s, A1[i].post, A1[i].run == 250 ? a250 : A1[i].run ? a260 : "");
		int r = p1d_tmpl_case(s, A1[i].pl, v, "the LOID", &h);
		bool ok = A1[i].want == 1 ? r == 1 : r != 0;
		if (!ok) SAY("  (%s: %d %s %s)\n", A1[i].name, r, r ? h.field : "clean", r ? h.what : "");
		expect(ok, A1[i].name);
	}
	/* THE CLASSES: each credential of t_p1c in the template's spelling (tmpl \s) x the loader's token forms x the three places */
	p1c_needles();
	static const char *const TF[] = { "bare", "quoted", "glued-comment", "over-long-after-quote", "comment-over-long",
					  "bad-escape-after-quote" };
	u32 all = 0, named = 0;
	for (int cr = 0; cr < (int)ARRAY_LEN(P1C_CREDS); cr++)
		for (u32 tf = 0; tf < ARRAY_LEN(TF); tf++)
			for (int pl = 0; pl < 3; pl++) {
				char t[512], q[512], line[2048];
				tspell(TP_S, &P1C_CREDS[cr], t);
				tspell(TP_QUOTED, &P1C_CREDS[cr], q);
				switch (tf) {
				case 0: snprintf(line, sizeof line, "65530 0 %s", t); break;
				case 1: snprintf(line, sizeof line, "65530 0 %s", q); break;
				case 2: snprintf(line, sizeof line, "65530 0 %s#\\q", t); break;
				case 3: snprintf(line, sizeof line, "65530 0 %s%s", q, a250); break;
				case 4: snprintf(line, sizeof line, "65530 0 %s#%s%s", t, a250, a250); break;
				default: snprintf(line, sizeof line, "65530 0 %s\\q", q); break;
				}
				int r = p1d_tmpl_case(&g_p1c, pl, line, P1C_CREDS[cr].name, &h);
				bool ok = tf == 5 ? r != 0 : r == 1;   /* (the last form the loader refuses: refused, as unreadable or by value) */
				all++;
				named += ok;
				p1d_name(nm, sizeof nm, "pf:p1d-tmpl-%s-%s-%s", P1C_CREDS[cr].id, TF[tf],
					 pl == 0 ? "mib_text" : pl == 1 ? "rows_text" : "a_template_file");
				expect(ok, nm);
				if (table) SAY("P1D %s|%s|%s|%s\n", P1C_CREDS[cr].id, TF[tf], pl == 0 ? "mib_text" : pl == 1 ? "rows" : "file",
					       r == 1 ? "seen" : r == 2 ? "refused-otherwise" : "NOT SEEN");
			}
	SAY("pf_test: P1d template token forms %u cases: %u as wanted\n", all, named);
	/* the loader refuses a token it cannot decode, and so does the scan (no credential needed): fail closed */
	{
		static const char *const BAD[] = { "65530 0 abc\\q", "65530 0 'x\\u0041'" };
		for (u32 i = 0; i < ARRAY_LEN(BAD); i++)
			for (int pl = 0; pl < 3; pl++) {
				int r = p1d_tmpl_case(&g_p1c, pl, BAD[i], "-", &h);
				p1d_name(nm, sizeof nm, "pf:p1d-tmpl-refused-token-%s-%s%s", i ? "u" : "q",
					 pl == 0 ? "mib_text" : pl == 1 ? "rows_text" : "a_template_file", "");
				expect(r == 2 && strstr(h.what, "cannot be read whole") && strstr(h.what, "template"), nm);
			}
		/* a 255-character value: the loader's decoder refuses it (its tmp[255]); 254 is taken */
		char t[600];
		memset(t, 'B', 300);
		t[300] = 0;
		snprintf(v, sizeof v, "65530 0 %.*s", 255, t);
		expect(p1d_tmpl_case(&g_p1c, 0, v, "-", &h) == 2 && strstr(h.what, "template"), "pf:p1d-tmpl-refused-token-255");
		snprintf(v, sizeof v, "65530 0 %.*s", 254, t);
		expect(p1d_tmpl_case(&g_p1c, 0, v, "-", &h) == 0, "pf:p1d-tmpl-254-taken");
		/* a comment holds what no token holds: the other views read it (here the LOID's first letter as JSON's \u in a comment) */
		pf_needles_init(s);
		pf_needle_add(s, "the LOID", PF_V_TEXT, P1D_LOID);
		expect(p1d_tmpl_case(s, 2, "65530 0 x # \\u005aQ LOID 4471 WXYZ", "the LOID", &h) == 1 && str_eq(h.field, "the file line 2"),
		       "pf:p1d-tmpl-comment-read-as-text");
		/* the line read in 1023-byte pieces, as the loader reads it: a comment of exactly 1023 bytes, then on the same line a row the
		 * loader reads as its next line */
		memset(w, 'C', 1100);
		w[1100] = 0;
		snprintf(v, sizeof v, "#%.*s65530 0 %s", 1022, w, loid_s);
		expect(p1d_tmpl_case(s, 2, v, "the LOID", &h) == 1, "pf:p1d-tmpl-long-line-read-in-pieces");
	}
	/* BLOCKER 2 — a text that is no strict JSON keeps its JSON escapes for the JSON-escape view: the reader's cases (a file) */
	pf_needles_init(s);
	pf_needle_add(s, "the LOID", PF_V_TEXT, P1D_LOID);
	pf_needle_add(s, "the PLOAM password", PF_V_SECRET, P1D_PW);
	{
		char u[256] = "";
		for (const char *c = P1D_LOID; *c; c++) snprintf(u + strlen(u), sizeof u - strlen(u), "\\u%04x", (u8)*c);
		char doc[1024];
		snprintf(doc, sizeof doc, "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_t\",\"label\":\"%s\"}}", u);
		static const char *const A2[] = { "pf:p1d-a2-trailing-garbage", "pf:p1d-a2-bom", "pf:p1d-a2-trailing-comma",
						  "pf:p1d-a2-depth33" };
		for (u32 i = 0; i < ARRAY_LEN(A2); i++) {
			if (i == 0) snprintf(d, sizeof d, "%s x", doc);
			if (i == 1) snprintf(d, sizeof d, "\xef\xbb\xbf%s", doc);
			if (i == 2) snprintf(d, sizeof d, "%.*s,}}", (int)strlen(doc) - 2, doc);
			if (i == 3) {
				u32 o = 0;
				for (int k = 0; k < 33; k++) d[o++] = '[';
				o += (u32)sprintf(d + o, "{\"label\":\"%s\"}", u);
				for (int k = 0; k < 33; k++) d[o++] = ']';
				d[o] = 0;
			}
			expect(!pf_scan_file(s, d, (u32)strlen(d), &h), A2[i]);
		}
		/* the PLOAM password as the product's JSON writer spells it (\" \\), the document no longer strict (run_a2b.sh) */
		snprintf(doc, sizeof doc, "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_t\",\"label\":\"pw Zq\\\"7#p\\\\W2m\"},"
			 "\"changes\":[]}");
		expect(!pf_scan_file(s, doc, (u32)strlen(doc), &h) && strstr(h.what, "the PLOAM password"), "pf:p1d-a2b-control-strict");
		snprintf(d, sizeof d, "%.*s],}", (int)strlen(doc) - 2, doc);
		expect(!pf_scan_file(s, d, (u32)strlen(d), &h), "pf:p1d-a2b-trailing-comma");
		snprintf(d, sizeof d, "%s\n#\n", doc);
		expect(!pf_scan_file(s, d, (u32)strlen(d), &h), "pf:p1d-a2b-stray-line");
		snprintf(d, sizeof d, "\xef\xbb\xbf%s", doc);
		expect(!pf_scan_file(s, d, (u32)strlen(d), &h), "pf:p1d-a2b-bom");
	}
	/* the inner string (d10_inner_bad): a string that starts like a document but is none — its escapes are read by the
	 * JSON-escape view, named by the string's path */
	{
		static const char in[] = "{\"texts\":{\"provisional\":\"\\u005aQ LOID 4471 WXYZ\"}} x";
		jbody(v, in, (u32)strlen(in), 3);
		snprintf(d, sizeof d, "{\"model\":{\"mib_rows_text\":\"%s\"}}", v);
		expect(p1d_json(s, d, "model.mib_rows_text", "the LOID", &h) == 1, "pf:p1d-d10-inner-bad");
	}
	/* THE CLASSES: near-JSON forms x the two escape depths (a file; a string of a document) x two spellings (the writer's literal
	 * escapes, every character \u00XX) x each credential of t_p1c — the JSON-escape view, again until nothing changes */
	p1c_needles();
	static const char *const NJ[] = { "trailing-comma", "stray-line", "bom", "trailing-char", "deep33" };
	all = named = 0;
	for (int cr = 0; cr < (int)ARRAY_LEN(P1C_CREDS); cr++)
		for (u32 nj = 0; nj < ARRAY_LEN(NJ); nj++)
			for (int depth = 1; depth <= 2; depth++)
				for (int jm = 0; jm < 2; jm++) {
					char body[2048], inner[8192], ib[16384];
					const struct p1c_cred *c = &P1C_CREDS[cr];
					jbody(body, (const char *)c->b, c->n, jm);
					snprintf(inner, sizeof inner, "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_t\",\"label\":\"%s\"}}",
						 body);
					char near[8192];
					u32 ln = (u32)strlen(inner);
					if (nj == 0) snprintf(near, sizeof near, "%.*s,}}", (int)ln - 2, inner);
					else if (nj == 1) snprintf(near, sizeof near, "%s\n#\n", inner);
					else if (nj == 2) snprintf(near, sizeof near, "\xef\xbb\xbf%s", inner);
					else if (nj == 3) snprintf(near, sizeof near, "%s x", inner);
					else {
						u32 o = 0;
						for (int k = 0; k < 33; k++) near[o++] = '[';
						o += (u32)snprintf(near + o, sizeof near - o, "%s", inner);
						for (int k = 0; k < 33; k++) near[o++] = ']';
						near[o] = 0;
					}
					int r;
					if (depth == 1) {
						r = pf_scan_file(&g_p1c, near, (u32)strlen(near), &h) ? 0 : 2;
					} else {
						jbody(ib, near, (u32)strlen(near), 3);
						snprintf(d, sizeof d, "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_t\",\"about\":\"%s\"}}", ib);
						r = p1d_json(&g_p1c, d, "device.about", c->name, &h);
					}
					/* (a file: refused, by its value or as a text the template reading cannot take; a string: by its value) */
					bool ok = depth == 1 ? r != 0 : r == 1;
					all++;
					named += ok;
					snprintf(nm, sizeof nm, "pf:p1d-nearjson-%s-%s-depth%d-%s", c->id, NJ[nj], depth, jm ? "u_all" : "literal");
					expect(ok, nm);
					if (table) SAY("P1D %s|%s|depth %d|%s|%s\n", c->id, NJ[nj], depth, jm ? "\\u all" : "literal",
						       r == 1 ? "seen" : r == 2 ? "refused-otherwise" : "NOT SEEN");
				}
	SAY("pf_test: P1d near-JSON %u cases: %u as wanted\n", all, named);
	/* the escape view again until nothing changes: a document inside a document's string, both no strict JSON (escaped twice) */
	pf_needles_init(s);
	pf_needle_add(s, "the LOID", PF_V_TEXT, P1D_LOID);
	{
		static const char in[] = "{\"a\":\"{\\\"b\\\":\\\"\\\\u005aQ LOID 4471 WXYZ\\\",}\",}";
		jbody(v, in, (u32)strlen(in), 3);
		snprintf(d, sizeof d, "{\"device\":{\"name\":\"x_t\",\"about\":\"%s\"}}", v);
		expect(p1d_json(s, d, "device.about", "the LOID", &h) == 1, "pf:p1d-escaped-twice");
	}
	/* an escape the reader reads as no character is kept, the text beside it read */
	snprintf(d, sizeof d, "{\"device\":{\"name\":\"x_t\",\"about\":\"C:\\\\users \\\\u005aQ LOID 4471 WXYZ\"}}");
	expect(p1d_json(s, d, "device.about", "the LOID", &h) == 1, "pf:p1d-escape-no-character-kept");
	snprintf(d, sizeof d, "{\"device\":{\"name\":\"x_t\",\"about\":\"C:\\\\users\\\\ZQ\"}}");
	expect(pf_scan_file(s, d, (u32)strlen(d), &h), "pf:p1d-escape-no-character-clean");
	/* each round after the first is made in place: an escape kept as written, right after a run with no escape, stays itself
	 * (round 2 reads \u then \u0030\u0030\u0035\u0061 = \u005a, round 3 the Z) */
	{
		static const char in[] = "ab\\\\u\\\\u0030\\\\u0030\\\\u0035\\\\u0061Q LOID 4471 WXYZ";
		jbody(v, in, (u32)strlen(in), 3);
		snprintf(d, sizeof d, "{\"device\":{\"name\":\"x_t\",\"about\":\"%s\"}}", v);
		expect(p1d_json(s, d, "device.about", "the LOID", &h) == 1, "pf:p1d-escape-in-place-kept");
	}
	/* past 32 rounds: refused */
	{
		u32 o = 0;
		o += (u32)sprintf(v, "{\"device\":{\"about\":\"\\\\u005c");
		for (int k = 0; k < 40; k++) o += (u32)sprintf(v + o, "u005c");
		sprintf(v + o, "\"}}");
		expect(!pf_scan_file(s, v, (u32)strlen(v), &h) && strstr(h.what, "escaped again"), "pf:p1d-escape-rounds-bounded");
	}
	/* the bytes view (jv_bytes) reads a string's text past a NUL, where jv_str's text ends (the LOID password, its first letter escaped
	 * so that no raw byte of the document shows it) */
	p1c_needles();
	snprintf(d, sizeof d, "{\"device\":{\"name\":\"x_t\",\"label\":\"a\\u0000\\u005aQLPWD8811\"}}");
	expect(p1d_json(&g_p1c, d, "device.label", "the LOID password", &h) == 1, "pf:p1d-bytes-view-after-nul");
	/* DEFECT 1 — a needle holding a byte 0x80-0xff in UTF-8, in a string that also holds a character at or above U+0100 (run_a3.sh) */
	pf_needles_init(s);
	{
		char a0[16];
		snprintf(a0, sizeof a0, "ZQ%cSER4471", 0xe9);
		pf_needle_add(s, "the EEPROM's serial number (A0h)", PF_V_TEXT, a0);
	}
	snprintf(d, sizeof d, "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_t\",\"label\":\"ZQ\xc3\xa9SER4471 \xe2\x86\x92\"}}");
	expect(p1d_json(s, d, "device.label", "A0h", &h) == 1, "pf:p1d-a3-utf8-plus-arrow");
	snprintf(d, sizeof d, "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_t\",\"label\":\"ZQ\\u00e9SER4471 \\u0100\"}}");
	expect(p1d_json(s, d, "device.label", "A0h", &h) == 1, "pf:p1d-a3-escaped-plus-u0100");
	/* DEFECT 2 — a hit in a KEY is named by its parent's path, never by the key's text (run_b.sh); a name holding a value in any
	 * case, inside a longer word, refuses as a name (no value's place is named by a name holding one) */
	pf_needles_init(s);
	pf_needle_add(s, "the LOID", PF_V_TEXT, P1D_LOID);
	pf_needle_add(s, "the LOID password", PF_V_TEXT, "1234567890");
	static const struct { const char *name, *doc, *field; } B[] = {
		{ "pf:p1d-b1-key", "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_t\",\"ZQ LOID 4471 WXYZ\":1}}",
		  "the name of a member in device" },
		{ "pf:p1d-b2-key-u", "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_t\",\"\\u005aQ LOID 4471 WXYZ\":1}}",
		  "the name of a member in device" },
		{ "pf:p1d-b3-rows-key", "{\"format\":4,\"kind\":\"export\",\"model\":{\"mib_rows_text\":\"{\\\"texts\\\":{\\\"ZQ\\\\u0020LOID 4471 WXYZ\\\":\\\"x\\\"}}\"}}",
		  "the name of a member in model.mib_rows_text.texts" },
		{ "pf:p1d-b4-top-key", "{\"ZQ LOID 4471 WXYZ\":1}", "the name of a member in the file" },
		{ "pf:p1d-b5-word-inside-a-name", "{\"model\":{\"cells\":{\"x1234567890y\":{\"text\":\"a 1234567890 b\"}}}}",
		  "the name of a member in model.cells" },
	};
	for (u32 i = 0; i < ARRAY_LEN(B); i++) {
		bool clean = pf_scan_file(s, B[i].doc, (u32)strlen(B[i].doc), &h);
		bool ok = !clean && str_eq(h.field, B[i].field) && strstr(h.what, "this unit's own value") && !strstr(h.field, "LOID") &&
			  !strstr(h.field, "1234567890") && !strstr(h.what, "ZQ");
		if (!ok) SAY("  (%s: %s / %s)\n", B[i].name, clean ? "clean" : h.field, clean ? "" : h.what);
		expect(ok, B[i].name);
	}
	/* DEFECT 4 — a rows document nested past 32 levels, an escaped LOID at its bottom (run_e2.sh): refused as unreadable */
	{
		u32 o = 0;
		static char deep[4096];
		for (int k = 0; k < 31; k++) deep[o++] = '[';
		o += (u32)sprintf(deep + o, "\"\\u005aQ LOID 4471 WXYZ\"");
		for (int k = 0; k < 31; k++) deep[o++] = ']';
		deep[o] = 0;
		jbody(v, deep, o, 3);
		snprintf(d, sizeof d, "{\"format\":4,\"kind\":\"export\",\"model\":{\"mib_rows_text\":\"%s\"}}", v);
		expect(!pf_scan_file(s, d, (u32)strlen(d), &h) && strstr(h.field, "model.mib_rows_text") && strstr(h.what, "nested"),
		       "pf:p1d-deep-refused");
	}
}

/* ------------------------------------------------------------------------------------------------------------ the writer */
static void t_allow(void)
{
	static const char *const WANT[] = { "name", "label", "evidence", "mib_text", "cells",
					    "ident_pad", "cp_hw_ver_sync", "iop_mask", "module_mib", "uni_type", "veip_layout", "pon_slot",
					    "ip_hosts", "sink_classes", "router_point", "me_types", "test_readings", "ext_lengths",
					    "refusals", "unsupported", "policy", "known_classes", "success_classes", "absent_classes", "classes",
					    "fixed_answers", "dying_gasp", "family", "router_advice", "model", "id" };
	static const char *const NOT[] = { "mib", "oem", "match", "lines", "operators", "src", "select", "ont_version", "x", "accept",
					   "quirks", "stack", "label_values", "sw_images", "omcc", "tm_option" };
	for (u32 i = 0; i < ARRAY_LEN(WANT); i++) {
		char nm[96];
		snprintf(nm, sizeof nm, "pf:allow-%s", WANT[i]);
		expect(pf_device_key_ok(WANT[i], (u32)strlen(WANT[i])), nm);
	}
	for (u32 i = 0; i < ARRAY_LEN(NOT); i++) {
		char nm[96];
		snprintf(nm, sizeof nm, "pf:deny-%s", NOT[i]);
		expect(!pf_device_key_ok(NOT[i], (u32)strlen(NOT[i])), nm);
	}
	/* the allow-list IS the table's: every first component of an exported row's lib_device is allowed (clause E's direction 1) */
	u32 bad = 0;
	for (size_t r = 0; r < PROFILE_FIELDS_N; r++) {
		const struct profile_field *f = &PROFILE_FIELDS[r];
		if (!f->lib_device) continue;
		char c[64];
		const char *p = f->lib_device;
		size_t l = strcspn(p, " .[");
		snprintf(c, sizeof c, "%.*s", (int)l, p);
		if (f->exported && !str_eq(c, "mib") && !pf_device_key_ok(c, (u32)strlen(c))) bad++;
	}
	expect(!bad, "pf:allow-is-the-table");
	/* r684 part IM1: a row NEVER in a profile (delivery, credential, hardware — the IP host's MAC address among them) has no
	 * library field, and no member named after it (its id's last part, its option's name) passes the allow-list: an import
	 * naming it is refused as a field this firmware does not know (t_writer pf:refuse-iphost-mac) */
	u32 never = 0, bad2 = 0;
	for (size_t r = 0; r < PROFILE_FIELDS_N; r++) {
		const struct profile_field *f = &PROFILE_FIELDS[r];
		if (f->exported) continue;
		const char *t = strrchr(f->id, '.'), *o = f->uci ? strrchr(f->uci, '.') : NULL;
		t = t ? t + 1 : f->id;
		never++;
		if (f->lib_device || pf_device_key_ok(t, (u32)strlen(t)) || (o && pf_device_key_ok(o + 1, (u32)strlen(o + 1)))) {
			SAY("  (pf:deny-never-rows: %s)\n", f->id);
			bad2++;
		}
	}
	expect(never > 10 && !bad2 && profile_field_find("hardware.iphost_mac") && !profile_field_find("hardware.iphost_mac")->exported,
	       "pf:deny-never-rows (the IP host's MAC address among them)");
}

/*@ (W1334 §5.5: omcid's answer is library format 4 — the device's entry, then its model) */
static const char ANSWER[] =
	"{\"device\":{\"name\":\"fgw6\",\"label\":\"MEO FGW6\",\"oem\":\"Altice\",\"match\":[{\"vendor_id\":\"PTIN\"}],\"lines\":[{}],"
	"\"evidence\":\"model\",\"model\":\"fgw6\"},\"model\":{\"id\":\"fgw6\","
	"\"cells\":{\"256.1\":{\"text\":\"PTIN\"},\"257.1\":{\"text\":\"GR141IG\"},\"256.2\":{\"text\":\"3NTRGW1330r020\",\"src\":\"DATA x\"},"
	"\"257.2\":{\"v\":134},\"256.4\":{\"v\":1}},"
	"\"family\":\"broadcom\",\"unsupported\":\"success\",\"mib\":\"fgw6.ini\","
	"\"mib_text\":\"256 0 PTIN 3NTRGW1330r020\\n\",\"policy\":{\"behaviours\":[\"dyn_pwr_later\"]},\"classes\":[{\"class\":336,\"src\":\"x\","
	"\"absent\":[13]}],\"bogus\":1},"
	"\"based_on\":{\"name\":\"fgw6\",\"key\":\"0123456789abcdef\",\"label\":\"MEO FGW6\",\"other\":1},"
	"\"changes\":[{\"field\":\"ont_version\",\"from\":\"a\",\"to\":\"b\",\"x\":1},{\"field\":\"policy\",\"row\":\"unknown_class=4\"}],"
	"\"stack_rows\":[\"-family.refusals\"]}";

static void t_writer(void)
{
	static char out[65536];
	char why[300];
	strbuf sb;
	struct jv v;
	const char *om = "{\"omcid\":{\"session\":{\"ploam_state\":5,\"since_mono_ms\":1000},\"olt\":{\"known\":true,"
			 "\"vendor_id\":\"48575443\",\"version\":\"4d413536303000000000000000000\"}}}";
	const char *st = "{\"omci_stats\":{\"page\":{\"created_s\":27},\"mib\":{\"resets\":2,\"last_reset_s\":500,\"uploads\":3}}}";
	const char *sv = "{\"services\":[{\"purpose\":\"internet\",\"delivered\":\"yes\"},{\"purpose\":\"tv\",\"delivered\":\"no\"}]}";
	struct pf_export_in in = { jv_at(ANSWER, ANSWER + strlen(ANSWER)), "MEO", "PT", jv_at(om, om + strlen(om)),
				   jv_at(st, st + strlen(st)), jv_at(sv, sv + strlen(sv)), 87000, "r681" };
	sb_init(&sb, out, sizeof out);
	int r = pf_export_write(&in, &sb, why, sizeof why);
	expect(r == 0, "pf:writer-ok");
	if (r) SAY("  (%s)\n", why);
	struct jv d = jv_at(out, out + sb.len);
	expect(jv_strict(out, sb.len, 32, true, &v), "pf:writer-one-json-text");
	char t[256];
	expect(jv_get_str(d, "device.name", t, sizeof t) && str_eq(t, "x_fgw6") && jv_get_str(d, "device.model", t, sizeof t) &&
	       str_eq(t, "x_fgw6") && jv_get_str(d, "model.id", t, sizeof t) && str_eq(t, "x_fgw6"), "pf:writer-name-x");
	expect(jv_get_str(d, "device.evidence", t, sizeof t) && str_eq(t, "provisional"), "pf:writer-evidence-provisional");
	expect(!jv_get(d, "device.oem", &v) && !jv_get(d, "device.match", &v) && !jv_get(d, "device.lines", &v) &&
	       !jv_get(d, "model.mib", &v) && !jv_get(d, "model.bogus", &v), "pf:writer-allow-list");
	expect(!strstr(out, "\"src\"") && !strstr(out, "DATA x"), "pf:writer-no-provenance");
	expect(jv_get(d, "model.mib_text", &v) && jv_get(d, "model.cells", &v) && strstr(out, "\"257.2\":{\"v\":134}") &&
	       jv_get(d, "model.classes", &v) &&
	       jv_get(d, "model.policy.behaviours", &v),
	       "pf:writer-fields-kept");
	expect(!jv_get(d, "based_on.other", &v) && jv_get_str(d, "based_on.key", t, sizeof t) && str_eq(t, "0123456789abcdef"),
	       "pf:writer-based-on");
	expect(!jv_get(d, "changes.0.x", &v) && jv_get_str(d, "changes.1.row", t, sizeof t), "pf:writer-changes");
	/*@ (W1334 part O6b: the family's switches are folded into the model by omcid — a member of the answer the writer does not
	 * know, r683's stack rows among them, is never written) */
	expect(!jv_get(d, "stack_rows", &v), "pf:writer-no-stack-rows");
	expect(jv_get_str(d, "line.operator", t, sizeof t) && str_eq(t, "MEO") && jv_get_str(d, "line.country", t, sizeof t) &&
	       jv_get_str(d, "line.olt.vendor", t, sizeof t) && str_eq(t, "HWTC"), "pf:writer-line");
	expect(jv_get_s64(d, "verdict.held_s", -1) == 86 && jv_get_s64(d, "verdict.mib_uploads", -1) == 3 &&
	       jv_get_s64(d, "verdict.mib_resets_24h", -1) == 2, "pf:writer-verdict");
	bool b = false;
	expect(jv_get(d, "verdict.services.0.delivered", &v) && jv_bool(v, &b) && b && jv_get(d, "verdict.services.1.delivered", &v) &&
	       jv_bool(v, &b) && !b, "pf:writer-services");
	expect(jv_get(d, "verdict.o5", &v) && jv_bool(v, &b) && b, "pf:writer-o5");
	/* resets older than 24 h of a boot older than 24 h: 0; recent in an old boot: unknown (null) */
	in.now_ms = 200000ull * 1000ull;
	sb_init(&sb, out, sizeof out);
	(void)pf_export_write(&in, &sb, why, sizeof why);
	d = jv_at(out, out + sb.len);
	expect(jv_get_s64(d, "verdict.mib_resets_24h", -1) == 0, "pf:writer-resets24-old");
	st = "{\"omci_stats\":{\"page\":{\"created_s\":27},\"mib\":{\"resets\":2,\"last_reset_s\":199000,\"uploads\":3}}}";
	in.stats = jv_at(st, st + strlen(st));
	sb_init(&sb, out, sizeof out);
	(void)pf_export_write(&in, &sb, why, sizeof why);
	d = jv_at(out, out + sb.len);
	expect(jv_get(d, "verdict.mib_resets_24h", &v) && jv_is_null(v), "pf:writer-resets24-unknown");
	/* refusals: a template named and not carried */
	const char *a2 = "{\"device\":{\"name\":\"x_a\"},\"model\":{\"id\":\"x_a\",\"mib\":\"fgw6.ini\"}}";
	in.answer = jv_at(a2, a2 + strlen(a2));
	sb_init(&sb, out, sizeof out);
	expect(pf_export_write(&in, &sb, why, sizeof why) != 0 && strstr(why, "template"), "pf:writer-refuses-mib-without-text");
	expect(pf_operator_ok("MEO") && pf_operator_ok("Vodafone D&E (Fibre)") && !pf_operator_ok(" x") && !pf_operator_ok("a\"b") &&
	       !pf_operator_ok("01234567890123456789012345678901234567890") && pf_country_ok("PT") && !pf_country_ok("pt"),
	       "pf:owner-texts");
}

/* ------------------------------------------------------------------------------------------------------------ import + plan */
static int import_of(const char *text, struct pf_imp *imp, char *dev, char *why)
{
	static char x[PF_FILE_MAX + 4096];
	strbuf d;
	sb_init(&d, dev, 70000);
	snprintf(x, sizeof x, "%s", text);
	if (t_fmt4(x, sizeof x) < 0)   /* (the tests' shorthand: the device's entry and model members together) */
		return -1;
	return pf_import_read(x, (u32)strlen(x), imp, &d, why, 300);
}

/* the loader's one-shot answer the plan projects — `omcid --check-profile FILE --resolve`'s line, its
 * persona.cells[] and owner.changes[] as omcid renders them (the members the projection reads, verbatim): a common row whose
 * owner's value differs (same false), one equal by MEANING but not by spelling (same true: never carried — the applet compares
 * nothing), a row the owner states nothing of (same null), a SHAPE row (same false), and the owner's settings as read — an option
 * taken, an option THE validator refused */ /*@ W1432 §5 (part P1b) */
static const char RESOLVED[] =
	"{\"ok\":true,\"error\":null,\"name\":\"x_fgw6\",\"devices\":95,\"stacks\":12,\"local\":[],"
	"\"persona\":{\"v\":2,\"cells\":["
	"{\"id\":\"vendor_id\",\"model\":{\"class\":\"diagnostic\",\"value\":\"PTIN\",\"hex\":\"5054494e\",\"state\":\"value\","
	"\"source\":\"model\",\"words\":null,\"inferred\":null},\"owner\":{\"class\":\"diagnostic\",\"value\":\"HWTC\",\"hex\":\"48575443\","
	"\"store\":\"unit\"},\"in_force\":{\"class\":\"diagnostic\",\"value\":\"HWTC\",\"hex\":\"48575443\",\"from\":\"unit\"},"
	"\"same\":false,\"runs\":null},"
	"{\"id\":\"equipment_id\",\"model\":{\"class\":\"personal\",\"value\":\"GR141IG\",\"hex\":\"47523134314947\",\"state\":\"value\","
	"\"source\":\"model\",\"words\":null,\"inferred\":null},\"owner\":{\"class\":\"personal\",\"value\":\"GR141IG\\\\0\",\"hex\":"
	"\"47523134314947\",\"store\":\"unit\"},\"in_force\":{\"class\":\"personal\",\"value\":\"GR141IG\\\\0\",\"hex\":"
	"\"47523134314947\",\"from\":\"unit\"},\"same\":true,\"runs\":null},"
	"{\"id\":\"ont_version\",\"model\":{\"class\":\"personal\",\"value\":null,\"hex\":null,\"state\":\"per unit\",\"source\":\"model\","
	"\"words\":\"each unit has its own\",\"inferred\":null},\"owner\":null,\"in_force\":{\"class\":\"personal\",\"value\":null,"
	"\"hex\":null,\"from\":\"module\"},\"same\":null,\"runs\":null},"
	"{\"id\":\"shape.uni_type\",\"model\":{\"class\":\"diagnostic\",\"value\":\"veip\",\"hex\":null,\"state\":\"value\",\"source\":\"model\","
	"\"words\":null,\"inferred\":null},\"owner\":{\"class\":\"diagnostic\",\"value\":\"pptp\",\"hex\":null,\"store\":\"unit\"},"
	"\"in_force\":{\"class\":\"diagnostic\",\"value\":\"pptp\",\"hex\":null,\"from\":\"unit\"},\"same\":false,\"runs\":null}]},"
	"\"owner\":{\"changes\":["
	"{\"uci\":\"gpon.onu.vendor_id\",\"n\":null,\"class\":\"diagnostic\",\"value\":\"HWTC\",\"field\":\"vendor_id\",\"state\":\"applied\",\"why\":null},"
	"{\"uci\":\"gpon.onu.ont_version\",\"n\":null,\"class\":\"personal\",\"value\":null,\"field\":\"ont_version\",\"state\":\"refused\","
	"\"why\":\"it is not text for a 14-byte field\"},"
	"{\"uci\":\"gpon.onu.uni_type\",\"n\":null,\"class\":\"diagnostic\",\"value\":\"pptp\",\"field\":\"shape.uni_type\",\"state\":\"applied\","
	"\"why\":null}],\"changes_n\":2}}";

/* the plan's overrides[] row of id, its text into out ("" = none) */
static void override_of(const char *plan, const char *id, char *out, u32 cap)
{
	struct jv d = jv_at(plan, plan + strlen(plan)), list, x;
	struct jit it;
	char rid[32];
	out[0] = 0;
	if (!jv_get(d, "overrides", &list) || !jit_start(list, &it))
		return;
	while (jit_next(&it, NULL, &x))
		if (jv_get_str(x, "id", rid, sizeof rid) && str_eq(rid, id) && x.n < cap) {
			memcpy(out, x.p, x.n);
			out[x.n] = 0;
		}
}

static void t_import(void)
{
	static char dev[PF_DEVICE_MAX + 4096], exp[PF_FILE_MAX], plan[65536], row[2048];
	char why[300];
	struct pf_imp imp;
	strbuf sb;
	struct jv v;
	/* the export of t_writer, imported */
	struct pf_export_in in = { jv_at(ANSWER, ANSWER + strlen(ANSWER)), NULL, NULL, { NULL, 0 }, { NULL, 0 }, { NULL, 0 }, 0, NULL };
	sb_init(&sb, exp, sizeof exp);
	expect(pf_export_write(&in, &sb, why, sizeof why) == 0, "pf:import-fixture");
	expect(import_of(exp, &imp, dev, why) == 0, "pf:import-ok");
	struct jv d = jv_at(dev, dev + strlen(dev));
	char t[200];
	expect(str_eq(imp.name, "x_fgw6") && imp.own_template && jv_get_str(d, "model.mib_text", t, sizeof t) &&
	       str_eq(t, "256 0 PTIN 3NTRGW1330r020\n"), "pf:import-one-file");
	expect(jv_get_s64(d, "format", 0) == 4 && !jv_get(d, "model.mib", &v) && jv_get_str(d, "device.evidence", t, sizeof t) &&
	       str_eq(t, "provisional") &&
	       jv_get_str(d, "device.model", t, sizeof t) && str_eq(t, "x_fgw6") && jv_get_str(d, "model.id", t, sizeof t) &&
	       str_eq(t, "x_fgw6"),
	       "pf:import-installed-form");
	/*@ THE PLAN (W1334 §5.6 "Writers", "overrides[] — THE IMPORT PLAN'S ALONE"; W1432 §5, part P1b): THE resolver's answer
	 * about the candidate, projected — the applet compares nothing */
	sb_init(&sb, plan, sizeof plan);
	expect(pf_plan(&imp, jv_at(RESOLVED, RESOLVED + strlen(RESOLVED)), &sb, why, sizeof why) == 0, "pf:plan-ok");
	struct jv dp = jv_at(plan, plan + sb.len), ck;
	expect(jv_strict(plan, sb.len, 32, true, &v) && jv_get_str(dp, "name", t, sizeof t) && str_eq(t, "x_fgw6") &&
	       jv_get_str(dp, "label", t, sizeof t) && str_eq(t, "MEO FGW6") && jv_get_str(dp, "base", t, sizeof t) &&
	       str_eq(t, "fgw6") && jv_get_str(dp, "grade", t, sizeof t) && str_eq(t, "provisional") && jv_get(dp, "checks", &ck) &&
	       jv_count(ck) == 3 && jv_get(dp, "overrides", &v) && jv_count(v) == 2, "pf:plan-form");
	expect(!jv_get(dp, "changes", &v) && !jv_get(dp, "diff", &v) && !jv_get(dp, "warnings", &v) && !jv_get(dp, "based_on", &v) &&
	       !jv_get(dp, "persona", &v) && !jv_get(dp, "owner", &v), "pf:plan-no-change-list");
	/* overrides[]: the rows of persona.cells[] whose `same` is false, owner and model AS RENDERED (every member, verbatim) */
	override_of(plan, "vendor_id", row, sizeof row);
	expect(str_eq(row, "{\"id\":\"vendor_id\",\"owner\":{\"class\":\"diagnostic\",\"value\":\"HWTC\",\"hex\":\"48575443\","
			   "\"store\":\"unit\"},\"model\":{\"class\":\"diagnostic\",\"value\":\"PTIN\",\"hex\":\"5054494e\",\"state\":"
			   "\"value\",\"source\":\"model\",\"words\":null,\"inferred\":null}}"), "pf:plan-override-as-rendered");
	override_of(plan, "shape.uni_type", row, sizeof row);
	expect(strstr(row, "\"owner\":{\"class\":\"diagnostic\",\"value\":\"pptp\"") != NULL, "pf:plan-shape-row");
	override_of(plan, "equipment_id", row, sizeof row);
	{
		bool e = !row[0];
		override_of(plan, "ont_version", row, sizeof row);
		expect(e && !row[0], "pf:plan-same-true-and-null-not-carried");
	}
	/* checks[]: the rows of owner.changes[] — a refused one ok false with the validator's words, never its text */
	expect(strstr(plan, "{\"uci\":\"gpon.onu.vendor_id\",\"item\":null,\"ok\":true,\"why\":null}") &&
	       strstr(plan, "{\"uci\":\"gpon.onu.ont_version\",\"item\":null,\"ok\":false,\"why\":\"it is not text for a 14-byte field\"}"),
	       "pf:plan-checks");
	/* an answer without the resolve: no plan — never a partial one */
	{
		static const char nores[] = "{\"ok\":true,\"error\":null,\"name\":\"x_fgw6\",\"devices\":95,\"stacks\":12,\"local\":[]}";
		sb_init(&sb, plan, sizeof plan);
		expect(pf_plan(&imp, jv_at(nores, nores + strlen(nores)), &sb, why, sizeof why) != 0 && strstr(why, "no answer"),
		       "pf:plan-needs-the-resolve");
	}
	/* a model's identity is its cells — the older form is refused at the read, by name */ /*@ W1382 (W1334 §5.5) */
	{
		static const char *const old = "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_v\",\"label_values\":{"
					       "\"sw_version\":\"V1.03.30.038\"}}}";
		expect(import_of(old, &imp, dev, why) != 0, "pf:import-older-form-refused");
		expect(strstr(why, "label_values") != NULL, "pf:import-older-form-named");
	}
	/*@ W1334 Part 4: an older format (r681-r683 wrote format 3) — ONE plain reason, read before any member */
	{
		static const char old_x[] = "{\"format\":3,\"kind\":\"export\",\"device\":{\"name\":\"x_a\",\"label_values\":"
					    "{\"sw_version\":\"V1\"}},\"older\":1}";
		static char d2[70000];
		struct pf_imp ix;
		char w2[300] = "";
		strbuf sd;
		sb_init(&sd, d2, sizeof d2);
		expect(pf_import_read(old_x, (u32)strlen(old_x), &ix, &sd, w2, sizeof w2) != 0 &&
		       str_eq(w2, "the export was made by an earlier firmware: make it again on this one"), "pf:import-earlier-format");
	}
	/* the refusals of the reader */
	static const struct { const char *text, *want, *name; } R[] = {
		{ "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_a\"},\"extra\":1}", "member", "pf:refuse-unknown-top" },
		{ "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_a\",\"secret_field\":1}}", "does not know", "pf:refuse-unknown-field" },
		/*@ (W1334 part O6b: r683's stack rows — the family's switches are folded into the model document) */
		{ "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_a\"},\"stack_rows\":[\"-family.refusals\"]}", "does not know: stack_rows", "pf:refuse-stack-rows" },
		{ "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_a\",\"mib\":\"fgw6.ini\"}}", "template", "pf:refuse-mib-by-name" },
		/* (r684 part IM1: the IP host's MAC address is this unit's — no field of a profile, by its option's name or its row's) */
		{ "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_a\",\"macaddr\":\"02:00:5e:10:00:01\"}}", "does not know: macaddr",
		  "pf:refuse-iphost-mac" },
		{ "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_a\"},\"model\":{\"iphost_mac\":\"02:00:5e:10:00:01\"}}",
		  "does not know: iphost_mac", "pf:refuse-iphost-mac-model" },
		/*@ (W1334 Part 4: an older format's one plain reason; a format-4 file that is no export is refused as before) */
		{ "{\"format\":2,\"kind\":\"export\",\"device\":{\"name\":\"x_a\"}}", "made by an earlier firmware", "pf:refuse-format" },
		{ "{\"format\":4,\"device\":{\"name\":\"x_a\"}}", "kind export", "pf:refuse-not-export" },
		{ "{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"X_Bad!\"}}", "name", "pf:refuse-bad-name" },
		{ "{\"format\":4,\"kind\":\"export\",\"device\":{},\"model\":{}}", "no name", "pf:refuse-no-name" },
		{ "[1]", "not a profile export", "pf:refuse-not-object" },
	};
	for (u32 i = 0; i < ARRAY_LEN(R); i++) {
		int r = import_of(R[i].text, &imp, dev, why);
		if (!r || !strstr(why, R[i].want)) SAY("  (%s: rc %d, %s)\n", R[i].name, r, why);
		expect(r != 0 && strstr(why, R[i].want), R[i].name);
	}
	/* a shipped name lands in the x_ space (never shadows the shipped device) */
	expect(import_of("{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"fgw6\",\"evidence\":\"model\"}}", &imp, dev, why) == 0 &&
	       str_eq(imp.name, "x_fgw6") && strstr(dev, "\"evidence\":\"provisional\"") && !strstr(dev, "\"evidence\":\"model\""),
	       "pf:import-shipped-name-and-evidence-forced");
	/* a provenance text is left out of the installed file, at any depth, and said */
	expect(import_of("{\"format\":4,\"kind\":\"export\",\"device\":{\"name\":\"x_a\",\"src\":\"n\",\"classes\":[{\"class\":1,"
			 "\"absent\":[2],\"absent_src\":\"z\"}]}}", &imp, dev, why) == 0 && !strstr(dev, "src") &&
	       imp.dropped_texts == 2, "pf:import-provenance-dropped");
	/* the caps */
	{
		static char big[PF_FILE_MAX + 64];
		memset(big, ' ', sizeof big - 1);
		big[sizeof big - 1] = 0;
		expect(import_of(big, &imp, dev, why) != 0 && strstr(why, "larger"), "pf:refuse-file-cap");
		/* (a template's own bound is the loader's, checked on the staged file: omcid_library.c device_of) */
	}
}

/* the row grammar the plan and the reader use is THE one (omng_prof_rows.h) */
static void t_rows(void)
{
	struct omng_prow r;
	char w[160];
	expect(omng_prow_parse(OMNG_PROW_SWITCH, "-family.refusals", &r, w, sizeof w) && r.scope == OMNG_PL_FAMILY && !r.on &&
	       !omng_prow_parse(OMNG_PROW_SWITCH, "-stack.refusals", &r, w, sizeof w), "pf:rows-grammar");   /* (r683's) */
}

int main(int argc, char **argv)
{
	const char *lib = NULL, *pdir = NULL;
	for (int i = 1; i + 1 < argc; i++) {
		if (str_eq(argv[i], "--library")) lib = argv[++i];
		else if (str_eq(argv[i], "--persona-dir")) pdir = argv[++i];
	}
	t_scan();
	t_p1c();
	t_p1c_word();
	t_p1d();
	t_shipped(lib, pdir);
	t_allow();
	t_writer();
	t_import();
	t_rows();
	SAY("pf_test: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
