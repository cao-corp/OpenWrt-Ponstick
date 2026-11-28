/* SPDX-License-Identifier: GPL-2.0-only */
/* gh_pure.c — the GitHub issue backend's PURE half (TASKS #764, W1274): the texts the module posts and the checks of what
 * GitHub answers. No syscalls: host-testable. gh_issue.h says what each function does. */
#include "gh_issue.h"
#include "../common/omng_status.h"
#include <string.h>

/* ------------------------------------------------------------------------------------------- encoders */
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

u32 gh_b64_len(u32 n)
{
	return (n + 2u) / 3u * 4u;
}

void gh_b64(strbuf *sb, const u8 *p, u32 n)
{
	char q[4];
	u32 i = 0;
	for (; i + 3u <= n; i += 3) {
		u32 v = ((u32)p[i] << 16) | ((u32)p[i + 1] << 8) | p[i + 2];
		q[0] = B64[v >> 18]; q[1] = B64[(v >> 12) & 63u]; q[2] = B64[(v >> 6) & 63u]; q[3] = B64[v & 63u];
		sb_putn(sb, q, 4);
	}
	if (i < n) {
		u32 v = (u32)p[i] << 16;
		if (i + 1 < n) v |= (u32)p[i + 1] << 8;
		q[0] = B64[v >> 18]; q[1] = B64[(v >> 12) & 63u];
		q[2] = (i + 1 < n) ? B64[(v >> 6) & 63u] : '=';
		q[3] = '=';
		sb_putn(sb, q, 4);
	}
}

void gh_urlenc(strbuf *sb, const char *s, u32 n)
{
	for (u32 i = 0; i < n && s[i]; i++) {
		u8 c = (u8)s[i];
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
			sb_putc(sb, (char)c);
		else sb_printf(sb, "%%%02X", c);
	}
}

static u32 utf8_cut(const char *s, u32 n, u32 max)
{
	if (n <= max) return n;
	u32 cut = max;
	while (cut > 0 && ((u8)s[cut] & 0xC0u) == 0x80u) cut--;
	return cut;
}

void gh_line(strbuf *sb, const char *s, u32 max)
{
	u32 n = (u32)strlen(s), cut = utf8_cut(s, n, max);
	for (u32 i = 0; i < cut; i++) sb_putc(sb, ((u8)s[i] < 0x20 || (u8)s[i] == 0x7f) ? ' ' : s[i]);
	if (cut < n) sb_puts(sb, "...");
}

void gh_text(strbuf *sb, const char *s, u32 max)
{
	u32 n = (u32)strlen(s), cut = utf8_cut(s, n, max);
	for (u32 i = 0; i < cut; i++) {
		u8 c = (u8)s[i];
		if (c == '\r') { sb_putc(sb, '\n'); if (i + 1 < cut && s[i + 1] == '\n') i++; continue; }
		if (c == '\n' || c == '\t' || (c >= 0x20 && c != 0x7f)) sb_putc(sb, (char)c);
	}
	if (cut < n) sb_puts(sb, "...");
}

/* ------------------------------------------------------------------------------------------- validators */
static bool all_in(const char *s, const char *extra, u32 lo, u32 hi)
{
	u32 n = 0;
	for (; s[n]; n++) {
		char c = s[n];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (extra && strchr(extra, c))))
			return false;
	}
	return n >= lo && n <= hi;
}

bool gh_token_ok(const char *t)
{
	return all_in(t, "_", 20, 255);
}

bool gh_user_code_ok(const char *c)
{
	for (const char *p = c; *p; p++)
		if (!((*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-')) return false;
	size_t n = strlen(c);
	return n >= 4 && n <= 16;
}

bool gh_verify_uri_ok(const char *u)
{
	size_t l = strlen(GH_VERIFY_PREFIX);
	if (strncmp(u, GH_VERIFY_PREFIX, l) || strlen(u) > 120) return false;
	return u[l] && all_in(u + l, "/_.-", 1, 100) && !strstr(u + l, "..");
}

bool gh_repo_ok(const char *r)
{
	const char *sl = strchr(r, '/');
	if (!sl || sl == r || !sl[1] || strchr(sl + 1, '/') || strlen(r) > 120) return false;
	for (const char *p = r; *p; p++)
		if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("_.-/", *p)))
			return false;
	return strcmp(sl + 1, ".") && strcmp(sl + 1, "..") && sl[-1] != '.';
}

bool gh_repo_from_url(const char *url, char *out, u32 cap)
{
	const char *pre = "https://github.com/";
	size_t l = strlen(pre);
	if (strncmp(url, pre, l)) return false;
	char r[128];
	strlcpy(r, url + l, sizeof r);
	size_t n = strlen(r);
	while (n && r[n - 1] == '/') r[--n] = 0;
	if (n > 4 && !strcmp(r + n - 4, ".git")) r[n -= 4] = 0;
	if (!gh_repo_ok(r) || n + 1 > cap) return false;
	strlcpy(out, r, cap);
	return true;
}

static bool scope_has(const char *g, const char *want)
{
	size_t w = strlen(want);
	for (const char *p = g; *p;) {
		while (*p == ',' || *p == ' ') p++;
		const char *e = p;
		while (*e && *e != ',' && *e != ' ') e++;
		if ((size_t)(e - p) == w && !strncmp(p, want, w)) return true;
		p = e;
	}
	return false;
}

bool gh_scopes_ok(const char *granted)
{
	return scope_has(granted, "gist") && scope_has(granted, "public_repo");
}

/* ------------------------------------------------------------------------------------------- the input */
static bool get_text(struct jv d, const char *path, char *out, u32 cap, const char **bad, const char *why)
{
	struct jv v;
	out[0] = 0;
	if (!jv_get(d, path, &v) || jv_is_null(v)) return true;
	if (!jv_str(v, out, cap)) { *bad = why; return false; }
	return true;
}

static bool get_flag(struct jv d, const char *path, bool *out, bool *set)
{
	struct jv v;
	if (set) *set = false;
	if (!jv_get(d, path, &v) || jv_is_null(v)) return true;
	if (!jv_bool(v, out)) return false;
	if (set) *set = true;
	return true;
}

static bool blank(const char *s)
{
	for (; *s; s++) if (*s != ' ' && *s != '\t' && *s != '\n' && *s != '\r') return false;
	return true;
}

const char *gh_input_parse(const char *doc, u32 n, struct gh_input *in)
{
	struct jv d;
	const char *bad = NULL;
	memset(in, 0, sizeof *in);
	if (!jv_strict(doc, n, 8, true, &d) || !jv_is(d, '{')) return "the input is not one JSON object";
	if (!get_text(d, "kind", in->kind, sizeof in->kind, &bad, "kind is not a short text")) return bad;
	if (!strcmp(in->kind, "feature")) strlcpy(in->kind, "suggestion", sizeof in->kind);
	if (strcmp(in->kind, "bug") && strcmp(in->kind, "suggestion")) return "kind must be bug or suggestion";
	if (!get_text(d, "comment", in->comment, sizeof in->comment, &bad, "the comment is longer than 8000 bytes")) return bad;
	if (blank(in->comment)) return "the comment is empty: say what goes wrong, or what you would like";
	if (!get_text(d, "details.country", in->country, sizeof in->country, &bad, "details.country is too long") ||
	    !get_text(d, "details.isp", in->isp, sizeof in->isp, &bad, "details.isp is too long") ||
	    !get_text(d, "details.ont", in->ont, sizeof in->ont, &bad, "details.ont is too long") ||
	    !get_text(d, "details.olt_maker", in->olt_maker, sizeof in->olt_maker, &bad, "details.olt_maker is too long"))
		return bad;
	if (!get_flag(d, "consent", &in->consent, NULL)) return "consent must be true or false";
	if (!get_flag(d, "report", &in->report, &in->report_set)) return "report must be true or false";
	if (!get_flag(d, "no_pack", &in->no_pack, NULL)) return "no_pack must be true or false";
	if (!in->report_set) in->report = !strcmp(in->kind, "bug");
	if (!get_text(d, "extra.name", in->extra_name, sizeof in->extra_name, &bad, "extra.name is too long") ||
	    !get_text(d, "extra.text", in->extra, sizeof in->extra, &bad, "extra.text is longer than 48 KiB"))
		return bad;
	if (in->extra_name[0]) {
		static const char *const reserved[] = { GH_F_README, GH_F_DETAILS, GH_F_INDEX };
		if (!all_in(in->extra_name, "_.-", 1, 60) || in->extra_name[0] == '.' || !strncmp(in->extra_name, GH_F_REPORT, strlen(GH_F_REPORT)))
			return "extra.name must be a plain file name";
		for (u32 i = 0; i < ARRAY_LEN(reserved); i++)
			if (!strcmp(in->extra_name, reserved[i])) return "extra.name is one of the gist's own files";
		if (blank(in->extra)) in->extra_name[0] = 0;
	}
	return NULL;
}

/* ------------------------------------------------------------------------------------------- the texts */
static bool bug(const struct gh_input *in) { return !strcmp(in->kind, "bug"); }

static void firmware(strbuf *sb, const struct gh_module *m)
{
	sb_puts(sb, "Peter-Pon ");
	gh_line(sb, m->rev[0] ? m->rev : "(revision unknown)", 60);
	if (m->built[0]) { sb_puts(sb, " (built "); gh_line(sb, m->built, 40); sb_putc(sb, ')'); }
}

void gh_issue_title(strbuf *sb, const struct gh_input *in, const struct gh_module *m)
{
	char first[160];
	u32 n = 0;
	const char *p = in->comment;
	while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++;
	for (; *p && *p != '\n' && *p != '\r' && n + 1 < sizeof first; p++) first[n++] = *p;
	first[n] = 0;
	sb_puts(sb, bug(in) ? "[Bug] " : "[Suggestion] ");
	gh_line(sb, first, 80);
	if (m->rev[0]) { sb_puts(sb, " ("); gh_line(sb, m->rev, 40); sb_putc(sb, ')'); }
}

static void body_text(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const char *gist_url, u32 cmax)
{
	sb_printf(sb, "**Kind:** %s  \n**Firmware:** ", bug(in) ? "bug report" : "suggestion");
	firmware(sb, m);
	sb_puts(sb, "  \n**Board:** ");
	gh_line(sb, m->board[0] ? m->board : "unknown", 80);
	sb_puts(sb, bug(in) ? "\n\n### What goes wrong\n" : "\n\n### What is wanted\n");
	gh_text(sb, in->comment, cmax);
	sb_puts(sb, "\n");
	if (gist_url) {
		sb_puts(sb, "\n### Details\nThe module's report (no personal data) and the line details are in a secret gist; anyone with the "
			"link can read it: ");
		sb_puts(sb, gist_url);
		sb_puts(sb, "\n");
	} else if (in->report)
		sb_puts(sb, "\n### Details\nThe module's report (no personal data): pon_report.tgz, attached below.\n");
	sb_puts(sb, "\n---\nSent from the module's own report form.\n");
}

void gh_issue_body(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const char *gist_url)
{
	body_text(sb, in, m, gist_url, 8000);
}

bool gh_details_any(const struct gh_input *in)
{
	return in->country[0] || in->isp[0] || in->ont[0] || in->olt_maker[0];
}

void gh_details_text(strbuf *sb, const struct gh_input *in)
{
	static const char *const lab[] = { "Country", "ISP", "Operator's ONT", "OLT maker" };
	const char *v[] = { in->country, in->isp, in->ont, in->olt_maker };
	for (u32 i = 0; i < ARRAY_LEN(lab); i++)
		if (v[i][0]) { sb_printf(sb, "%s: ", lab[i]); gh_line(sb, v[i], 96); sb_putc(sb, '\n'); }
}

void gh_gist_readme(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const struct gh_report *r)
{
	sb_printf(sb, "# Peter-Pon %s\n\n- firmware: ", bug(in) ? "bug report" : "suggestion");
	firmware(sb, m);
	sb_puts(sb, "\n- board: ");
	gh_line(sb, m->board[0] ? m->board : "unknown", 80);
	sb_puts(sb, "\n\n## Line details (given by the owner; \"I don't know\" when left empty)\n");
	if (gh_details_any(in)) gh_details_text(sb, in);
	else sb_puts(sb, "none given\n");
	sb_puts(sb, "\n## The module's report\n");
	if (r->have) {
		sb_printf(sb, "The logger's report WITHOUT personal data (serials, passwords, addresses and the OLT's identity are "
			  "stripped): %ld bytes, SHA-256 %s, %s.\n", r->bytes, r->sha256, r->fresh ? "packed just before posting" :
			  "the logger's latest pack");
		if (r->parts == 1) sb_puts(sb, "Restore it: `base64 -d " GH_F_REPORT " > pon_report.tgz`\n");
		else sb_printf(sb, "In %u parts; restore it: `cat " GH_F_REPORT ".* | base64 -d > pon_report.tgz`\n", r->parts);
		if (r->index_bytes > 0) sb_puts(sb, GH_F_INDEX " is the report's own index (what each file of it holds).\n");
	} else {
		sb_puts(sb, "Not included");
		if (r->note[0]) { sb_puts(sb, ": "); gh_line(sb, r->note, 230); }
		sb_puts(sb, ".\n");
	}
}

static void jstr_or_null(strbuf *sb, const char *s)
{
	if (s && s[0]) omng_json_str(sb, s);
	else sb_puts(sb, "null");
}

void gh_gist_details(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const struct gh_report *r)
{
	sb_puts(sb, "{\"schema\":\"peterpon-issue/1\",\"kind\":");
	omng_json_str(sb, in->kind);
	sb_puts(sb, ",\"firmware\":{\"revision\":");
	jstr_or_null(sb, m->rev);
	sb_puts(sb, ",\"built\":");
	jstr_or_null(sb, m->built);
	sb_puts(sb, "},\"board\":");
	jstr_or_null(sb, m->board);
	sb_puts(sb, ",\"details\":{\"country\":");
	jstr_or_null(sb, in->country);
	sb_puts(sb, ",\"isp\":");
	jstr_or_null(sb, in->isp);
	sb_puts(sb, ",\"ont\":");
	jstr_or_null(sb, in->ont);
	sb_puts(sb, ",\"olt_maker\":");
	jstr_or_null(sb, in->olt_maker);
	sb_puts(sb, "},\"report\":");
	if (r->have) {
		sb_printf(sb, "{\"bytes\":%ld,\"sha256\":\"%s\",\"fresh\":%s,\"parts\":%u,\"files\":[", r->bytes, r->sha256,
			  r->fresh ? "true" : "false", r->parts);
		for (u32 i = 0; i < r->parts; i++) {
			if (r->parts == 1) sb_puts(sb, "\"" GH_F_REPORT "\"");
			else sb_printf(sb, "%s\"" GH_F_REPORT ".%03u\"", i ? "," : "", i);
		}
		sb_printf(sb, "],\"index\":%s}", r->index_bytes > 0 ? "true" : "false");
	} else {
		sb_puts(sb, "{\"bytes\":null,\"note\":");
		jstr_or_null(sb, r->note);
		sb_putc(sb, '}');
	}
	sb_puts(sb, ",\"extra\":");
	jstr_or_null(sb, in->extra_name);
	sb_puts(sb, "}\n");
}

bool gh_fallback_url(strbuf *sb, const struct gh_input *in, const struct gh_module *m, bool *cut)
{
	static char title[256], body[12 * 1024];
	strbuf tb, bb;
	u32 cmax = 8000, mark = sb->len;
	*cut = false;
	sb_init(&tb, title, sizeof title);
	gh_issue_title(&tb, in, m);
	for (int round = 0; round < 64; round++) {
		sb_init(&bb, body, sizeof body);
		body_text(&bb, in, m, NULL, cmax);
		sb->len = mark;
		sb->overflow = false;
		if (sb->cap > mark) sb->buf[mark] = 0;
		sb_printf(sb, "https://github.com/%s/issues/new?title=", m->repo);
		gh_urlenc(sb, title, tb.len);
		sb_puts(sb, "&body=");
		gh_urlenc(sb, body, bb.len);
		if (!sb->overflow && !bb.overflow && sb->len - mark <= GH_URL_MAX) return true;
		u32 cl = (u32)strlen(in->comment);
		if (cmax > cl) cmax = cl;
		if (cmax == 0) break;
		cmax = cmax * 3u / 4u;
		*cut = true;
	}
	return false;
}
