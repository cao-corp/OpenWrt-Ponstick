/* SPDX-License-Identifier: GPL-2.0-only */
/* gh_pure_test.c — gh_issue's PURE half on the host (ASan/UBSan): the encoders, the validators of what GitHub answers, the input
 * document and the texts. make test-gh_issue runs it before the qemu half. */ /*@ TASKS #764, W1274 */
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
	/*@ RFC 4648 §10 */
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

	/* the model reports' input, labels, titles; the frames; the sealed text */ /*@ W1446 part RP */
	static struct gh_input mi;
	const char *mw = "{\"kind\":\"model_works\",\"model_report\":{\"model\":{\"device\":\"g010g_r\"},\"original_is_model\":\"no\"}}";
	CHECK(!gh_input_parse(mw, (u32)strlen(mw), &mi) && !strcmp(mi.device, "g010g_r") && !strcmp(mi.original, "no") && mi.model_report_n &&
	      !mi.report && gh_model_kind(&mi));
	static char lb[128];
	strbuf lbs;
	sb_init(&lbs, lb, sizeof lb);
	gh_labels(&lbs, &mi);
	CHECK(!strcmp(lb, "\"model-works\",\"model:g010g_r\""));
	sb_init(&tb, t, sizeof t);
	gh_issue_title(&tb, &mi, &m);
	CHECK(!strncmp(t, "[Model works] g010g_r", 21));
	/* the body's first sentence, from the document (a label wins over the device; missing numbers said so) */
	static char ws[512];
	strbuf wss;
	const char *mw2 = "{\"kind\":\"model_works\",\"model_report\":{\"model\":{\"device\":\"zte_f601\",\"label\":\"ZTE F601\"},"
			  "\"services_delivered\":1,\"hours_in_o5\":12.5}}";
	CHECK(!gh_input_parse(mw2, (u32)strlen(mw2), &mi));
	sb_init(&wss, ws, sizeof ws);
	gh_works_sentence(&wss, &mi);
	CHECK(!strcmp(ws, "ZTE F601 works on this line: 1 service delivered, 12.5 hours in service. The operator's own ONT is this "
			  "model: unknown."));
	const char *mw3 = "{\"kind\":\"model_works\",\"device\":\"g010g_r\",\"original_is_model\":\"no\",\"model_report\":{}}";
	CHECK(!gh_input_parse(mw3, (u32)strlen(mw3), &mi));
	sb_init(&wss, ws, sizeof ws);
	gh_works_sentence(&wss, &mi);
	CHECK(!strcmp(ws, "g010g_r works on this line: the services delivered not reported, the hours in service not reported. The "
			  "operator's own ONT is this model: no."));
	CHECK(gh_consent_text("model_works") == (const char *)GH_CONSENT_TEXT_WORKS || !strcmp(gh_consent_text("model_works"), GH_CONSENT_TEXT_WORKS));
	CHECK(!gh_consent_text("x") && !strcmp(gh_consent_text(NULL), GH_CONSENT_TEXT));
	const char *bad_o = "{\"kind\":\"model_works\",\"original_is_model\":\"maybe\"}";
	CHECK(gh_input_parse(bad_o, (u32)strlen(bad_o), &mi) != NULL);
	const char *md0 = "{\"kind\":\"model_data\",\"device\":\"g010g_r\"}";
	CHECK(gh_input_parse(md0, (u32)strlen(md0), &mi) != NULL);          /* neither session nor sealed */
	const char *md1 = "{\"kind\":\"model_data\",\"sealed\":\"/tmp/s\"}";
	CHECK(gh_input_parse(md1, (u32)strlen(md1), &mi) != NULL);          /* no device */
	const char *md2 = "{\"kind\":\"model_data\",\"device\":\"../x\",\"sealed\":\"/tmp/s\"}";
	CHECK(gh_input_parse(md2, (u32)strlen(md2), &mi) != NULL);          /* not a device name */
	const char *md3 = "{\"kind\":\"model_data\",\"device\":\"zte_f601\",\"session\":\"/tmp/omci-ng-foreign/session.txt\"}";
	CHECK(!gh_input_parse(md3, (u32)strlen(md3), &mi) && !strcmp(mi.session, "/tmp/omci-ng-foreign/session.txt"));
	sb_init(&lbs, lb, sizeof lb);
	gh_labels(&lbs, &mi);
	CHECK(!strcmp(lb, "\"model-data\",\"model:zte_f601\""));
	u8 fm[48];
	u32 fl = 0;
	const char *f44 = "00014f0a0002000000000000000000000000000000000000000000000000000000000000000000000000002f";
	CHECK(strlen(f44) == 88 && gh_frame_parse(f44, fm, &fl) && fl == 44 && gh_frame_dir(fm) == 0);     /* AR: the OLT's */
	CHECK(!gh_frame_parse("00014f0a00020000", fm, &fl));                                            /* too short */
	char f0b[89];
	strcpy(f0b, f44);
	f0b[7] = 'b';
	CHECK(!gh_frame_parse(f0b, fm, &fl));                                                            /* device id 0x0b */
	char fz[89];
	strcpy(fz, f44);
	fz[10] = 'g';
	CHECK(!gh_frame_parse(fz, fm, &fl));                                                             /* not hex */
	fm[2] = 0x2f;
	CHECK(gh_frame_dir(fm) == 1);                                                                    /* AK: the ONT's */
	fm[2] = 0x11;
	CHECK(gh_frame_dir(fm) == 1);                                                                    /* an AVC */
	CHECK(gh_sealed_ok("MA5671A-SEALED-1\nAQQA+/==\n", 26) && !gh_sealed_ok("MA5671A-SEALED-2\nAQQA\n", 22) &&
	      !gh_sealed_ok("MA5671A-SEALED-1\nAQ QA\n", 23));
	CHECK(gh_seal_text_len(57) == 17 + 76 + 1 && gh_seal_text_len(58) == 17 + 80 + 2);

	if (fails) { fprintf(stderr, "gh_pure_test: %d failed\n", fails); return 1; }
	puts("gh_pure_test: all passed");
	return 0;
}
