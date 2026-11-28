/* SPDX-License-Identifier: GPL-2.0-only */
/* gh_pure_test.c — gh_issue's PURE half on the host (ASan/UBSan): the encoders, the validators of what GitHub answers, the input
 * document and the texts (TASKS #764, W1274). make test-gh_issue runs it before the qemu half. */
#include "gh_issue.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char *b64(const char *s)
{
	static char o[256];
	strbuf sb;
	sb_init(&sb, o, sizeof o);
	gh_b64(&sb, (const u8 *)s, (u32)strlen(s));
	return o;
}

int main(void)
{
	/* RFC 4648 §10 */
	CHECK(!strcmp(b64(""), ""));
	CHECK(!strcmp(b64("f"), "Zg=="));
	CHECK(!strcmp(b64("fo"), "Zm8="));
	CHECK(!strcmp(b64("foo"), "Zm9v"));
	CHECK(!strcmp(b64("foob"), "Zm9vYg=="));
	CHECK(!strcmp(b64("fooba"), "Zm9vYmE="));
	CHECK(!strcmp(b64("foobar"), "Zm9vYmFy"));
	CHECK(gh_b64_len(0) == 0 && gh_b64_len(1) == 4 && gh_b64_len(3) == 4 && gh_b64_len(4) == 8 && gh_b64_len(675000) == 900000);

	char u[128];
	strbuf ub;
	sb_init(&ub, u, sizeof u);
	gh_urlenc(&ub, "a b&c=d/é~", 12);
	CHECK(!strcmp(u, "a%20b%26c%3Dd%2F%C3%A9~"));

	CHECK(gh_token_ok("gho_16C7e42F292c6912E7710c838347Ae178B4a"));
	CHECK(!gh_token_ok("gho_short"));
	CHECK(!gh_token_ok("gho_has space 12345678901234567890"));
	CHECK(!gh_token_ok("gho_newline\n12345678901234567890"));
	CHECK(gh_user_code_ok("WDJB-MJHT") && !gh_user_code_ok("wdjb-mjht") && !gh_user_code_ok("AB") && !gh_user_code_ok("A<B>C-DEFG"));
	CHECK(gh_verify_uri_ok("https://github.com/login/device"));
	CHECK(!gh_verify_uri_ok("https://github.com.evil.example/login/device"));
	CHECK(!gh_verify_uri_ok("https://evil.example/login/device"));
	CHECK(!gh_verify_uri_ok("http://github.com/login/device"));
	CHECK(!gh_verify_uri_ok("https://github.com/../x"));
	CHECK(!gh_verify_uri_ok("https://github.com/login?x=<script>"));
	char repo[128];
	CHECK(gh_repo_from_url("https://github.com/metal-stress/peter-pon-openwrt-falcon", repo, sizeof repo) &&
	      !strcmp(repo, "metal-stress/peter-pon-openwrt-falcon"));
	CHECK(gh_repo_from_url("https://github.com/o/r.git/", repo, sizeof repo) && !strcmp(repo, "o/r"));
	CHECK(!gh_repo_from_url("https://github.com/only-owner", repo, sizeof repo));
	CHECK(!gh_repo_from_url("https://gitlab.com/o/r", repo, sizeof repo));
	CHECK(!gh_repo_from_url("https://github.com/o/r/x", repo, sizeof repo));
	CHECK(gh_scopes_ok("gist,public_repo") && gh_scopes_ok("public_repo gist") && gh_scopes_ok("repo,gist,public_repo"));
	CHECK(!gh_scopes_ok("gist") && !gh_scopes_ok("public_repository,gist") && !gh_scopes_ok(""));

	static struct gh_input in;
	const char *d1 = "{\"kind\":\"bug\",\"comment\":\"line one\\nline two\",\"details\":{\"country\":\"PT\",\"isp\":\"X\"},\"consent\":true}";
	CHECK(gh_input_parse(d1, (u32)strlen(d1), &in) == NULL);
	CHECK(in.consent && in.report && !in.no_pack && !strcmp(in.country, "PT") && !in.ont[0]);
	const char *d2 = "{\"kind\":\"feature\",\"comment\":\"dark theme\"}";
	CHECK(gh_input_parse(d2, (u32)strlen(d2), &in) == NULL && !strcmp(in.kind, "suggestion") && !in.report && !in.consent);
	const char *bad[] = { "{\"kind\":\"rant\",\"comment\":\"x\"}", "{\"kind\":\"bug\",\"comment\":\" \\n \"}", "[1]", "{\"kind\":\"bug\"",
			      "{\"kind\":\"bug\",\"comment\":\"x\",\"consent\":\"yes\"}",
			      "{\"kind\":\"bug\",\"comment\":\"x\",\"extra\":{\"name\":\"README.md\",\"text\":\"t\"}}",
			      "{\"kind\":\"bug\",\"comment\":\"x\",\"extra\":{\"name\":\"../x\",\"text\":\"t\"}}",
			      "{\"kind\":\"bug\",\"comment\":\"x\",\"extra\":{\"name\":\"pon_report.tgz.b64.000\",\"text\":\"t\"}}" };
	for (u32 i = 0; i < ARRAY_LEN(bad); i++) CHECK(gh_input_parse(bad[i], (u32)strlen(bad[i]), &in) != NULL);

	/* the texts: the details never in the issue, always in the gist */
	CHECK(gh_input_parse(d1, (u32)strlen(d1), &in) == NULL);
	struct gh_module m;
	memset(&m, 0, sizeof m);
	strcpy(m.rev, "r683");
	strcpy(m.board, "Huawei MA5671A");
	strcpy(m.repo, "o/r");
	static char t[256], b[16384];
	strbuf tb, bb;
	sb_init(&tb, t, sizeof t);
	gh_issue_title(&tb, &in, &m);
	CHECK(!strcmp(t, "[Bug] line one (r683)"));
	sb_init(&bb, b, sizeof b);
	gh_issue_body(&bb, &in, &m, "https://gist.github.com/u/abc");
	CHECK(strstr(b, "line one\nline two") && strstr(b, "https://gist.github.com/u/abc") && strstr(b, "Huawei MA5671A"));
	CHECK(!strstr(b, "PT") && !strstr(b, "Country"));
	struct gh_report rep;
	memset(&rep, 0, sizeof rep);
	sb_init(&bb, b, sizeof b);
	gh_gist_readme(&bb, &in, &m, &rep);
	CHECK(strstr(b, "Country: PT") && strstr(b, "ISP: X"));

	/* the fallback: within the URL bound, the comment cut when it must be, said so */
	static char big[8100];
	for (u32 i = 0; i < sizeof big - 1; i++) big[i] = (i % 7) ? 'a' : ' ';
	strcpy(in.comment, big);
	static char url[GH_URL_MAX + 512];
	strbuf ul;
	sb_init(&ul, url, sizeof url);
	bool cut = false;
	CHECK(gh_fallback_url(&ul, &in, &m, &cut) && cut && ul.len <= GH_URL_MAX && !strncmp(url, "https://github.com/o/r/issues/new?title=", 40));
	strcpy(in.comment, "short");
	sb_init(&ul, url, sizeof url);
	CHECK(gh_fallback_url(&ul, &in, &m, &cut) && !cut && strstr(url, "short"));

	if (fails) { fprintf(stderr, "gh_pure_test: %d failed\n", fails); return 1; }
	puts("gh_pure_test: all passed");
	return 0;
}
