/* SPDX-License-Identifier: GPL-2.0-only */
/* gpon_keys.c — THE option validator (W1023): one function every writer and the bring-up call, over the registry's format table
 * (gpon_keys.h GPON_KEY_FORM[]). Why one: a writer that refuses nothing hands the reader a value it then refuses where nobody
 * sees it — `omng agent try` accepted uvlan=banana and 99999 and the refusal appeared only after the apply, in the Service Map
 * (W1022 50, 51); an out-of-range rogue repeat count made the bring-up's gtc_cfg_set fail as a whole, so the PLOAM password was
 * never set and one ERR line was the only sign (W1020 O3). Where a reader has a grammar of its own this file CALLS that
 * grammar instead of restating it: the identity texts (omng_ident.h), the local intent (omng_intent.c, omcid's own parser), the
 * GPON serial and the PLOAM password (config_onu co_pure.c, what the boot hands the driver), the OMCC versions (co_omcc_known, the
 * list omcid's MIB build uses), the SFP A0h fields and bit rate (sfp_img.c, what the EEPROM monitor writes), the owner's identity
 * rows (omng_prof_rows.h: the library loader's and omcid's resolver's one grammar, W1189 §1.3). PURE. */
#include "gpon_keys.h"
#include "omng_ident.h"
#include "omng_intent.h"
#include "omng_prof_rows.h"
#include "../config_onu/co_pure.h"
#include "../sfp_i2c/sfp_img.h"
#include "base/base.h"
#include "str/str.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const struct gpon_key_form *gk_form(const char *key)
{
	for (u32 i = 0; key && i < GPON_KEY_FORM_N; i++)
		if (!strcmp(GPON_KEY_FORM[i].key, key))
			return &GPON_KEY_FORM[i];
	return NULL;
}

static bool secret_key(const char *key)
{
	for (u32 i = 0; i < GPON_KEYS_N; i++)
		if (!strcmp(GPON_KEYS[i].key, key))
			return (GPON_KEYS[i].flags & GK_SECRET) != 0;
	return false;
}

/* a decimal number, digits only (no sign, no blank, no leading '+'), within lo..hi */
static bool dec_in(const char *s, unsigned lo, unsigned hi)
{
	unsigned long long x = 0;
	if (!*s)
		return false;
	for (; *s; s++) {
		if (*s < '0' || *s > '9')
			return false;
		x = x * 10u + (unsigned)(*s - '0');
		if (x > 0xffffffffull)
			return false;
	}
	return x >= lo && x <= hi;
}

/* THE LCT device rule (gpon_keys.h gk_lct_device) */
void gk_lct_device(char *out, size_t cap, const char *netifd_dev, const char *device, const char *ifname)
{
	const char *src = netifd_dev && netifd_dev[0] ? netifd_dev : device ? device : ifname ? ifname : "";
	size_t n = src == ifname ? strcspn(src, " \t") : strlen(src);
	if (!cap)
		return;
	if (n >= cap)
		n = 0;   /* a name that does not fit is no device (never a cut one) */
	memcpy(out, src, n);
	out[n] = 0;
}

/* THE number grammar of the options omcid reads as a mask or an id (GKF_NUM; gk_num in gpon_keys.h) */
bool gk_num(const char *s, unsigned *out)
{
	u64 x = 0;
	u32 base = 10, n = 0;
	if (!s)
		return false;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
		base = 16;
		s += 2;
	}
	for (; *s; s++, n++) {
		u32 d;
		if (*s >= '0' && *s <= '9') d = (u32)(*s - '0');
		else if (base == 16 && *s >= 'a' && *s <= 'f') d = (u32)(*s - 'a' + 10);
		else if (base == 16 && *s >= 'A' && *s <= 'F') d = (u32)(*s - 'A' + 10);
		else return false;
		x = x * base + d;
		if (x > 0xffffffffull)
			return false;
	}
	if (!n)
		return false;
	if (out)
		*out = (unsigned)x;
	return true;
}

static bool enum_has(const char *list, const char *v)
{
	size_t n = strlen(v);
	for (const char *p = list; p && *p;) {
		const char *e = strchr(p, '|');
		size_t l = e ? (size_t)(e - p) : strlen(p);
		if (l == n && !strncmp(p, v, n))
			return true;
		p = e ? e + 1 : NULL;
	}
	return false;
}

static bool printable(const char *s)
{
	for (; *s; s++)
		if ((unsigned char)*s < 0x20 || (unsigned char)*s > 0x7e)
			return false;
	return true;
}

static bool ipv4(const char *s, bool prefix_ok)
{
	unsigned part = 0, n = 0, digits = 0;
	for (;; s++) {
		if (*s >= '0' && *s <= '9') {
			if (digits && part == 0)
				return false;                   /* no leading zero */
			part = part * 10u + (unsigned)(*s - '0');
			if (part > 255 || ++digits > 3)
				return false;
			continue;
		}
		if (!digits)
			return false;
		n++;
		if (*s == '.' && n < 4) {
			part = digits = 0;
			continue;
		}
		if (n != 4)
			return false;
		if (!*s)
			return true;
		return *s == '/' && prefix_ok && dec_in(s + 1, 0, 32) && strlen(s + 1) <= 2;
	}
}

static bool is_hex(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool mac(const char *s)
{
	for (int i = 0; i < 6; i++) {
		for (int k = 0; k < 2; k++, s++)
			if (!is_hex(*s))
				return false;
		if (i < 5 && *s++ != ':')
			return false;
	}
	return !*s;
}

static bool safe_char(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("._@:+=%,/^-", c);
}

/* ---- GKF_PERSONA (W1153) / GKF_PSTACK (W1189): the installed library's device / stack names, as the program learned them
 *      (gpon_keys.h) ---- */
static char g_pdev[GK_PERSONA_LIST_MAX], g_pstk[GK_PSTACK_LIST_MAX];
static bool g_pdev_set, g_pstk_set;

bool gk_persona_name_ok(const char *s)
{
	if (!s || !s[0] || strlen(s) > 24 || !(s[0] >= 'a' && s[0] <= 'z') || !strcmp(s, "auto") || !strcmp(s, "generic"))
		return false;
	for (const char *q = s; *q; q++)
		if (!((*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == '_'))
			return false;
	return true;
}

/* a '|' separated list of library names -> buf (cap bytes); NULL = none known (*set false) */
static bool names_set(char *buf, size_t cap, bool *set, const char *list)
{
	char one[32];
	*set = false;
	buf[0] = 0;
	if (!list)
		return true;
	if (strlen(list) >= cap)
		return false;
	for (const char *p = list; *p;) {
		const char *e = strchr(p, '|');
		size_t l = e ? (size_t)(e - p) : strlen(p);
		if (l >= sizeof one)
			return false;
		memcpy(one, p, l);
		one[l] = 0;
		if (!gk_persona_name_ok(one))
			return false;
		p = e ? e + 1 : p + l;
		if (e && !*p)
			return false;   /* a trailing '|' */
	}
	memcpy(buf, list, strlen(list) + 1);
	*set = true;
	return true;
}

bool gk_persona_devices_set(const char *list) { return names_set(g_pdev, sizeof g_pdev, &g_pdev_set, list); }
const char *gk_persona_devices(void) { return g_pdev_set ? g_pdev : NULL; }
bool gk_persona_stacks_set(const char *list) { return names_set(g_pstk, sizeof g_pstk, &g_pstk_set, list); }
const char *gk_persona_stacks(void) { return g_pstk_set ? g_pstk : NULL; }

/* `omcid --library-names` -> both lists (gpon_keys.h) */
bool gk_library_names_set(const char *text)
{
	static char dev[GK_PERSONA_LIST_MAX], stk[GK_PSTACK_LIST_MAX];
	strbuf d, s;
	(void)gk_persona_devices_set(NULL);
	(void)gk_persona_stacks_set(NULL);
	if (!text)
		return false;
	sb_init(&d, dev, sizeof dev);
	sb_init(&s, stk, sizeof stk);
	for (const char *p = text; *p;) {
		const char *e = strchr(p, '\n');
		size_t l = e ? (size_t)(e - p) : strlen(p);
		char one[32];
		strbuf *to;
		if (l < 3 || p[1] != ' ' || (p[0] != 'd' && p[0] != 's') || l - 2 >= sizeof one)
			return false;
		memcpy(one, p + 2, l - 2);
		one[l - 2] = 0;
		to = p[0] == 'd' ? &d : &s;   /* (each name is judged where the lists are set, below: names_set) */
		if (to->len)
			sb_putc(to, '|');
		sb_puts(to, one);
		p = e ? e + 1 : p + l;
	}
	if (!sb_ok(&d) || !sb_ok(&s) || !gk_persona_devices_set(dev) || !gk_persona_stacks_set(stk)) {
		(void)gk_persona_devices_set(NULL);
		(void)gk_persona_stacks_set(NULL);
		return false;
	}
	return true;
}

/* ---- GKF_PROW (W1189): a list of the owner's rows — the row kind its arg names, and the words a row of that kind may name */
static int prow_kind(const char *arg)
{
	static const char *const K[] = { "quirk", "answer", "attr", "class", "fact" };
	static const int V[] = { OMNG_PROW_QUIRK, OMNG_PROW_ANSWER, OMNG_PROW_ATTR, OMNG_PROW_CLASS, OMNG_PROW_FACT };
	for (u32 i = 0; arg && i < ARRAY_LEN(K); i++)
		if (!strcmp(arg, K[i]))
			return V[i];
	return -1;
}

static const char *const *prow_words(int k)
{
	return k == OMNG_PROW_QUIRK ? omng_prow_quirk_words() : k == OMNG_PROW_ANSWER ? omng_prow_action_words() :
	       k == OMNG_PROW_FACT ? omng_prow_fact_words() : NULL;
}

static void put_words(strbuf *sb, const char *const *w, const char *sep)
{
	for (u32 i = 0; w && w[i]; i++) {
		if (i)
			sb_puts(sb, sep);
		sb_puts(sb, w[i]);
	}
}

/* a library name list ('|' separated) in words: ", " separated */
static void put_names(strbuf *sb, const char *list)
{
	for (const char *p = list; *p; p++) {
		if (*p == '|')
			sb_puts(sb, ", ");
		else
			sb_putc(sb, *p);
	}
}

unsigned gk_list_max(const struct gpon_key_form *f) { return f && f->kind == GKF_PROW ? f->hi : 0u; }

unsigned gk_list_items(const char *value)
{
	unsigned n = 0;
	for (const char *p = value; p && *p;) {
		p += strspn(p, " ");
		if (!*p)
			break;
		n++;
		p += strcspn(p, " ");
	}
	return n;
}

void gk_format_text(const struct gpon_key_form *f, char *out, size_t cap)
{
	if (!cap)
		return;
	out[0] = 0;
	if (!f)
		return;
	switch (f->kind) {
	case GKF_UINT: snprintf(out, cap, "a number from %u to %u", f->lo, f->hi); break;
	case GKF_NUM: snprintf(out, cap, "a number from %u to %u (decimal, or hex after 0x)", f->lo, f->hi); break;
	case GKF_ENUM: {
		char t[128];
		size_t k = 0;
		for (const char *p = f->arg; p && *p && k + 3 < sizeof t; p++) {
			if (*p == '|') { t[k++] = ','; t[k++] = ' '; }
			else t[k++] = *p;
		}
		t[k] = 0;
		snprintf(out, cap, strchr(f->arg, '|') ? "one of: %s" : "%s", t);
		break;
	}
	case GKF_WORD: snprintf(out, cap, "one word (no space)"); break;
	case GKF_TEXT: snprintf(out, cap, "printable text, up to %u characters", f->hi); break;
	case GKF_SAFE: snprintf(out, cap, "up to %u letters, digits or . _ @ : + = %% , / ^ -", f->hi); break;
	case GKF_FILE: snprintf(out, cap, "a file name, up to %u characters", f->hi); break;
	case GKF_IDENT: snprintf(out, cap, "text for a %u-byte field (\\0 = a zero byte, \\xHH = any byte)", f->hi); break;
	case GKF_SERIAL: snprintf(out, cap, "4 letters and 8 hex digits, or 16 hex digits"); break;
	case GKF_PLOAM: snprintf(out, cap, "up to 10 printable characters (text) or 20 hex digits (hex)"); break;
	case GKF_OMCC: snprintf(out, cap, "an OMCC version: 128-134, 150, 160-164 or 176-180"); break;
	case GKF_UVLAN: case GKF_MCVLAN: snprintf(out, cap, "a VLAN from 0 to 4094, or u"); break;
	case GKF_TVLAN: snprintf(out, cap, "pairs router:operator[@priority], comma separated, at most 16"); break;
	case GKF_MGMT: snprintf(out, cap, "a VLAN from 1 to 4094"); break;
	case GKF_MCAST: snprintf(out, cap, "a VLAN from 1 to 4094, or router[@0-7]:operator (e.g. 43@5:40)"); break;
	case GKF_IPV4: snprintf(out, cap, f->lo ? "an IPv4 address, optionally /prefix" : "an IPv4 address"); break;
	case GKF_MAC: snprintf(out, cap, "a MAC address (six hex pairs, colon separated)"); break;
	case GKF_A0: snprintf(out, cap, f->lo == SFP_A0V_OUI ? "three hex bytes xx:xx:xx" : f->lo == SFP_A0V_DATE ?
			      "YYMMDD and an optional 1-2 character lot code" : "up to %u printable characters, not starting with a space",
			      f->lo == SFP_A0V_REV ? 4u : 16u); break;
	case GKF_BR: snprintf(out, cap, "a number from 1 to 255, or factory"); break;
	case GKF_PERSONA:
		if (g_pdev_set && g_pdev[0]) {
			strbuf sb;
			sb_init(&sb, out, (u32)cap);
			sb_puts(&sb, "auto, generic, or a device of the persona library: ");
			put_names(&sb, g_pdev);
		} else {
			snprintf(out, cap, g_pdev_set ? "auto or generic (the persona library has no device)" :
				 "auto or generic (no persona library could be read)");
		}
		break;
	case GKF_PSTACK:
		if (g_pstk_set && g_pstk[0]) {
			strbuf sb;
			sb_init(&sb, out, (u32)cap);
			sb_puts(&sb, "empty, or a stack of the persona library: ");
			put_names(&sb, g_pstk);
		} else {
			snprintf(out, cap, g_pstk_set ? "empty (the persona library has no stack)" :
				 "empty (no persona library could be read)");
		}
		break;
	case GKF_PROW: {
		strbuf sb;
		int k = prow_kind(f->arg);
		sb_init(&sb, out, (u32)cap);
		sb_printf(&sb, "up to %u items, each ", f->hi);
		if (k == OMNG_PROW_QUIRK) {
			sb_puts(&sb, "+WORD or -WORD (WORD one of: ");
			put_words(&sb, prow_words(k), ", ");
			sb_putc(&sb, ')');
		} else if (k == OMNG_PROW_ANSWER) {
			sb_puts(&sb, "CLASS.ACTION[.INSTANCE][/MASK]=RESULT (CLASS and INSTANCE 0-65535, ACTION one of: ");
			put_words(&sb, prow_words(k), ", ");
			sb_puts(&sb, "; MASK the request's attribute mask 0x0001-0xffff, for set, get, get_next, get_current_data and "
				"set_table only; RESULT 0-7 or 9)");
		} else if (k == OMNG_PROW_ATTR) {
			sb_puts(&sb, "CLASS.N=r, rw, absent or present (CLASS 0-65535, N 1-16)");
		} else if (k == OMNG_PROW_CLASS) {
			sb_puts(&sb, "CLASS=absent or present (CLASS 0-65535)");
		} else if (k == OMNG_PROW_FACT) {
			sb_puts(&sb, "+SCOPE.FACT or -SCOPE.FACT (SCOPE device or stack, FACT one of: ");
			put_words(&sb, prow_words(k), ", ");
			sb_putc(&sb, ')');
		}
		break;
	}
	}
}

void gk_form_spec(const struct gpon_key_form *f, char *out, size_t cap)
{
	strbuf sb;
	if (!cap)
		return;
	out[0] = 0;
	if (!f)
		return;
	sb_init(&sb, out, (u32)cap);
	switch (f->kind) {
	case GKF_UINT: sb_printf(&sb, "uint:%u:%u", f->lo, f->hi); break;
	case GKF_NUM: sb_printf(&sb, "num:%u:%u", f->lo, f->hi); break;
	case GKF_ENUM: sb_printf(&sb, "enum:%s", f->arg ? f->arg : ""); break;
	case GKF_WORD: sb_puts(&sb, "word"); break;
	case GKF_TEXT: sb_printf(&sb, "text:%u", f->hi); break;
	case GKF_SAFE: sb_printf(&sb, "safe:%u", f->hi); break;
	case GKF_FILE: sb_printf(&sb, "file:%u", f->hi); break;
	case GKF_IDENT: sb_printf(&sb, "ident:%u", f->hi); break;
	case GKF_SERIAL: sb_puts(&sb, "serial"); break;
	case GKF_PLOAM: sb_printf(&sb, "ploam:%u", (unsigned)CO_PLOAM_LEN); break;
	case GKF_OMCC:
		sb_puts(&sb, "omcc:");
		for (u32 v = 0, n = 0; v <= 255; v++)
			if (co_omcc_known(v))
				sb_printf(&sb, n++ ? ",%u" : "%u", v);
		break;
	case GKF_UVLAN: case GKF_MCVLAN: sb_printf(&sb, "uvlan:0:%u", OMCID_INTENT_VID_MAX); break;   /* (TASKS #740: one grammar) */
	case GKF_TVLAN: sb_printf(&sb, "tvlan:0:%u:%u:%u", OMCID_INTENT_VID_MAX, OMCID_INTENT_PCP_MAX, OMCID_INTENT_TR_MAX); break;
	case GKF_MGMT: sb_printf(&sb, "mgmt:%u:%u", OMCID_INTENT_MGMT_MIN, OMCID_INTENT_VID_MAX); break;
	case GKF_MCAST: sb_printf(&sb, "mcast:%u:%u", OMCID_INTENT_MGMT_MIN, OMCID_INTENT_VID_MAX); break;
	case GKF_IPV4: sb_puts(&sb, f->lo ? "ipv4:prefix" : "ipv4"); break;
	case GKF_MAC: sb_puts(&sb, "mac"); break;
	case GKF_A0:
		sb_printf(&sb, "a0:%s:%u", f->lo == SFP_A0V_OUI ? "oui" : f->lo == SFP_A0V_DATE ? "date" : "text",
			  f->lo < SFP_A0V_N ? sfp_a0v_fields[f->lo].len : 0u);
		break;
	case GKF_BR: sb_printf(&sb, "br:%u:%u", SFP_BR_MIN, SFP_BR_MAX); break;
	/* W1153: the two words + the installed library's device names, as an enum (LuCI's validator has the kind already) */
	case GKF_PERSONA: sb_printf(&sb, "enum:auto|generic%s%s", g_pdev_set && g_pdev[0] ? "|" : "", g_pdev_set ? g_pdev : ""); break;
	/* W1189: the installed library's stacks (LuCI's validator: empty or one of them) */
	case GKF_PSTACK: sb_printf(&sb, "pstack:%s", g_pstk_set ? g_pstk : ""); break;
	/* W1189: the row kind, the most items, the words a row of that kind may name (omng_prof_rows.h) */
	case GKF_PROW: {
		const char *const *w = prow_words(prow_kind(f->arg));
		sb_printf(&sb, "prow:%s:%u", f->arg ? f->arg : "", f->hi);
		if (w) {
			sb_putc(&sb, ':');
			put_words(&sb, w, "|");
		}
		break;
	}
	}
	if (!sb_ok(&sb))
		out[0] = 0;
}

static int refuse(char *why, size_t cap, const char *key, const char *value, const char *reason)
{
	if (cap) {
		if (secret_key(key) || !value)
			snprintf(why, cap, "%s: %s", key, reason);
		else
			snprintf(why, cap, "%s: \"%.48s\" is %s", key, value, reason);
	}
	return GK_REFUSED;
}

int gk_check(const char *key, const char *value, gk_get_fn get, void *u, char *why, size_t cap)
{
	const struct gpon_key_form *f = gk_form(key);
	char fmt[160], r[200];
	if (cap)
		why[0] = 0;
	if (!f) {
		if (cap)
			snprintf(why, cap, "%s: not in the module's option registry", key ? key : "(no key)");
		return GK_UNKNOWN;
	}
	if (!value || !*value)
		return GK_OK;                       /* empty: the option's default */
	gk_format_text(f, fmt, sizeof fmt);
	snprintf(r, sizeof r, "not %s", fmt);
	switch (f->kind) {
	case GKF_UINT:
		return dec_in(value, f->lo, f->hi) ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_NUM: {
		unsigned v;
		return gk_num(value, &v) && v >= f->lo && v <= f->hi ? GK_OK : refuse(why, cap, key, value, r);
	}
	case GKF_ENUM:
		return enum_has(f->arg, value) ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_WORD:
		if (!printable(value) || strpbrk(value, " \t"))
			return refuse(why, cap, key, value, r);
		return GK_OK;
	case GKF_TEXT:
		return printable(value) && strlen(value) <= f->hi ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_SAFE:
		for (const char *p = value; *p; p++)
			if (!safe_char(*p))
				return refuse(why, cap, key, value, r);
		return strlen(value) <= f->hi ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_FILE:
		if (!printable(value) || strpbrk(value, "/ \t") || !strcmp(value, ".") || !strcmp(value, "..") || strlen(value) > f->hi)
			return refuse(why, cap, key, value, r);
		return GK_OK;
	case GKF_IDENT: {
		/* the identity grammar's own rules (omng_ident.h; LuCI's vIdent): printable, no blank at either end, no quote, every
		 * backslash an escape, the bytes fit the field, a 0x00 only as trailing padding */
		u8 b[64];
		size_t n = strlen(value);
		if (!printable(value) || value[0] == ' ' || value[n - 1] == ' ' || strchr(value, '\''))
			return refuse(why, cap, key, value, r);
		for (const char *p = value; (p = strchr(p, '\\')); p++)
			if (!(p[1] == '0' || (p[1] == 'x' && is_hex(p[2]) && is_hex(p[3]))))
				return refuse(why, cap, key, value, "a backslash that starts neither \\0 nor \\xHH");
		if (!omng_ident_fits(value, f->hi))
			return refuse(why, cap, key, value, r);
		memset(b, 0, sizeof b);
		(void)omng_ident_decode(value, b, f->hi < sizeof b ? f->hi : (u32)sizeof b);
		return omng_ident_tail_zero(b, f->hi) ? GK_OK : refuse(why, cap, key, value, "a \\0 that is not trailing padding");
	}
	case GKF_SERIAL: {
		char out[CO_SN_TEXT_LEN];
		return co_sn_config(value, out) == CO_ID_SET ? GK_OK : refuse(why, cap, key, value, r);
	}
	case GKF_PLOAM: {
		u8 b[CO_PLOAM_LEN];
		const char *fm = get ? get(u, "gpon.onu.ploam_password_fmt") : NULL;
		int rc = co_ploam_bytes(fm ? fm : "", value, b);
		explicit_bzero(b, sizeof b);
		return rc >= 0 ? GK_OK : refuse(why, cap, key, NULL, co_ploam_error(rc));
	}
	case GKF_OMCC:
		/* TASKS #707: the refusal names what the stock firmware sent for any other code (co_pure.h CO_OMCC_STOCK_ELSE) */
		snprintf(r, sizeof r, "not %s (%s)", fmt, CO_OMCC_STOCK_ELSE);
		return dec_in(value, 0, 255) && co_omcc_known((u32)strtoul(value, NULL, 10)) ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_UVLAN: case GKF_TVLAN: case GKF_MGMT: case GKF_MCAST: case GKF_MCVLAN: {
		static struct omcid_intent in;      /* (1.4 KB: not on a module thread's stack) */
		int rc = omcid_svc_intent_parse(f->kind == GKF_UVLAN ? value : NULL, f->kind == GKF_TVLAN ? value : NULL,
						f->kind == GKF_MGMT ? value : NULL, &in);
		if (f->kind == GKF_MCAST)
			rc = omcid_intent_mcast_parse(value, &in);
		else if (f->kind == GKF_MCVLAN)
			rc = omcid_svc_intent_parse_mc(value, &in);
		if (rc == 0)
			return GK_OK;
		if (in.n_ref) {
			char t[160];
			snprintf(t, sizeof t, "\"%s\" is %s", in.ref[0].text, in.ref[0].why);
			if (cap)
				snprintf(why, cap, "%s: %s", key, t);
			return GK_REFUSED;
		}
		return refuse(why, cap, key, value, r);
	}
	case GKF_IPV4:
		return ipv4(value, f->lo != 0) ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_MAC:
		return mac(value) ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_A0: {
		u8 b[SFP_A0V_MAXLEN];
		int rc = sfp_a0v_parse(f->lo, value, b);
		return rc >= 0 ? GK_OK : refuse(why, cap, key, value, sfp_a0v_error(rc));
	}
	case GKF_BR: {
		u8 v;
		return sfp_br_parse(value, &v) != SFP_BR_SRC_INVALID ? GK_OK : refuse(why, cap, key, value, r);
	}
	case GKF_PERSONA:
		/* W1153: the two words, or a name of the list the program set (the installed library's devices) */
		if (!strcmp(value, "auto") || !strcmp(value, "generic"))
			return GK_OK;
		return gk_persona_name_ok(value) && g_pdev_set && enum_has(g_pdev, value) ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_PSTACK:
		/* W1189: a name of the list the program set (the installed library's stacks); empty (above) = the automatic choice */
		return gk_persona_name_ok(value) && g_pstk_set && enum_has(g_pstk, value) ? GK_OK : refuse(why, cap, key, value, r);
	case GKF_PROW: {
		/* W1189: one item, or items separated by ONE space (a C reader's view of a list); each item through THE row grammar
		 * (omng_prof_rows.h), and at most hi of them */
		int k = prow_kind(f->arg);
		unsigned n = 0;
		if (k < 0)
			return refuse(why, cap, key, NULL, "a list of a kind the validator does not know");
		if (!printable(value) || value[0] == ' ' || value[strlen(value) - 1] == ' ')
			return refuse(why, cap, key, value, "not rows separated by one space");
		for (const char *p = value; *p;) {
			size_t l = strcspn(p, " ");
			char item[96], pw[200];
			struct omng_prow row;
			if (!l)
				return refuse(why, cap, key, value, "not rows separated by one space (an empty item)");
			if (l >= sizeof item)
				return refuse(why, cap, key, NULL, "a row longer than any row of its kind");
			memcpy(item, p, l);
			item[l] = 0;
			pw[0] = 0;
			if (!omng_prow_parse((enum omng_prow_kind)k, item, &row, pw, sizeof pw)) {
				if (cap)
					snprintf(why, cap, "%s: the row \"%.48s\" is refused: %s", key, item,
						 pw[0] ? pw : "not a row of this list");
				return GK_REFUSED;
			}
			n++;
			p += l;
			if (*p)
				p++;
		}
		if (n > f->hi) {
			if (cap)
				snprintf(why, cap, "%s: %u rows, at most %u", key, n, f->hi);
			return GK_REFUSED;
		}
		return GK_OK;
	}
	}
	return refuse(why, cap, key, value, "of a kind the validator does not know");
}
