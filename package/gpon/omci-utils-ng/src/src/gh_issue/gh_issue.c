/* SPDX-License-Identifier: GPL-2.0-only */
/* gh_issue.c — the GitHub issue backend (TASKS #764, W1274; design port_scoping/a4_specs/W1274_github_issue_backend.md).
 *
 *   gh_issue status                      the login (logged in, the GitHub account, a login waiting for its code), the repository
 *   gh_issue reachable [--timeout S]     can the module reach api.github.com: route, DNS, TCP, TLS with the pinned roots, GET /
 *   gh_issue login start                 GitHub's device flow: a user code + the page where the owner enters it
 *   gh_issue login poll                  one poll, at GitHub's interval (sooner: answered from the file, no network); slow_down
 *                                        lengthens the interval; the token is stored 0600 when the owner has approved
 *   gh_issue logout                      the module forgets its login (and says where to revoke it on GitHub)
 *   gh_issue submit --input FILE|- [--dry-run | --detach]   the secret gist (report + details), then the public issue linking
 *                                        it; --dry-run: exactly what a send would post (the issue, the gist, the report, and the
 *                                        by-hand route: the prefilled new-issue URL), no network, no login
 *   gh_issue fallback --input FILE|- [--detach]   no internet: the prefilled new-issue URL, the report to download, the details
 *   gh_issue consent                     the sentence the owner agrees to before a post (LuCI's form, the agent's github door)
 *
 * THE JOB (TASKS #777 R2, W1281): a send (submit, fallback) is ONE job at a time for the whole module — LuCI's form and
 * `omng agent issue --submit` alike. It holds OMNG_GH_JOB_LOCK for its whole run (a second send waits 2 s, then answers busy)
 * and records its action and, at the end, its answer in OMNG_GH_JOB; `status` reports both as job {running, action, result}.
 * --detach validates the input (bad input, consent, login: answered at once), takes the job, then runs it in a child of its own
 * session that inherits the held lock and answers {"code":"started"} at once (a report upload outlasts one rpcd call).
 *
 * Every answer is ONE JSON object on stdout ({"ok":…,"code":…, …}); a non-zero exit also says why in one line on stderr.
 * Exit: 0 done · 2 usage / a bad input · 3 consent missing · 4 not logged in · 5 GitHub not reachable · 6 refused / failed / busy.
 *
 * THE INPUT (submit, fallback): {"kind":"bug"|"suggestion", "comment":TEXT, "details":{"country","isp","ont","olt_maker"},
 * "consent":true, "report":BOOL (default: true for a bug), "no_pack":BOOL, "wait_s":N, "extra":{"name","text"}}.
 *
 * WHAT NEVER LEAVES THE FILE: the token. No answer, no line on stderr, no log names it; the token file is 0600, written whole
 * (temp + rename), outside every directory the logger or a backup reads (omng_paths.h OMNG_GH_TOKEN). A pending login's device
 * code is a credential while it lives (0600, RAM). GitHub answering 401 makes the module forget the token.
 * CONSENT: submit refuses (rc 3) without consent:true — the owner has read that the gist is readable by anyone with its link and
 * that the issue is public. THE REPORT: only an archive whose OWN INDEX.txt says it was made without consent (omng_report.h),
 * read from the descriptor that is hashed and sent; asked for a new one, only one the logger finished after the asking.
 * ROOT: every file is read under $OMNG_GH_ROOT when set (the tests' sandbox); /proc is the real one. */
#define _GNU_SOURCE
#include "gh_issue.h"
#include "io/io.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "sha256/sha256.h"
#include "../common/omng_paths.h"
#include "../common/omng_status.h"
#include "../common/omng_release.h"
#include "omng_report.h"                    /* (by -Isrc/common: a mutant build puts its copy beside gh_issue.c) */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/file.h>
#include <sys/stat.h>

extern char **environ;                 /* POSIX: the program declares it (musl: <unistd.h> only with _GNU_SOURCE) */

#define REVOKE_HOW "Withdraw the module's access on GitHub too: Settings > Applications > Authorized OAuth Apps > Revoke"

/* ------------------------------------------------------------------------------------------- the answer */
static char g_out[96 * 1024];
static strbuf g_o;
static char g_err[400];

static void head(bool ok, const char *code)
{
	sb_init(&g_o, g_out, sizeof g_out);
	sb_printf(&g_o, "{\"ok\":%s,\"code\":", ok ? "true" : "false");
	omng_json_str(&g_o, code);
}

static void job_record(const char *answer, u32 n);

static int done(int rc)
{
	sb_puts(&g_o, "}\n");
	if (g_o.overflow) {
		static const char ovf[] = "{\"ok\":false,\"code\":\"internal\",\"error\":\"the answer did not fit\"}\n";
		job_record(ovf, sizeof ovf - 2);
		io_write_all(1, ovf, sizeof ovf - 1);
		io_write_str(2, "gh_issue: the answer did not fit in its buffer\n");
		return GH_FAILED;
	}
	job_record(g_o.buf, g_o.len - 1);
	io_write_all(1, g_o.buf, g_o.len);
	if (rc && g_err[0]) {
		char l[480];
		int n = snprintf(l, sizeof l, "gh_issue: %s\n", g_err);
		if (n > 0) io_write_all(2, l, (size_t)MIN((u32)n, (u32)sizeof l - 1));
	}
	return rc;
}

static int refuse(int rc, const char *code, const char *fmt, ...) ATTR_PRINTF(3, 4);
static int refuse(int rc, const char *code, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(g_err, sizeof g_err, fmt, ap);
	va_end(ap);
	head(false, code);
	sb_puts(&g_o, ",\"error\":");
	omng_json_str(&g_o, g_err);
	return done(rc);
}

static void put_str(const char *key, const char *v)
{
	sb_printf(&g_o, ",\"%s\":", key);
	if (v && v[0]) omng_json_str(&g_o, v);
	else sb_puts(&g_o, "null");
}

/* ------------------------------------------------------------------------------------------- the watchdog */
/* the whole run is bounded: past it the answer is a time-out (written with write(2) only: async-signal-safe) */
static char g_wd[256];
static size_t g_wd_n;
/* a running job: its state file with the time-out as the answer, written by wd_fire (open / write / rename: async-signal-safe) */
static char g_wd_state[512], g_wd_path[512], g_wd_tmp[520];
static size_t g_wd_state_n;

static void wd_fire(int sig)
{
	(void)sig;
	if (g_wd_state_n) {
		int fd = open(g_wd_tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
		if (fd >= 0) {
			ssize_t ws = write(fd, g_wd_state, g_wd_state_n);
			(void)ws;
			close(fd);
			rename(g_wd_tmp, g_wd_path);
		}
	}
	ssize_t w = write(1, g_wd, g_wd_n);
	(void)w;
	static const char e[] = "gh_issue: GitHub did not answer in time\n";
	w = write(2, e, sizeof e - 1);
	(void)w;
	_exit(GH_UNREACHABLE);
}

static void wd_arm(u32 secs)
{
	g_wd_n = (size_t)snprintf(g_wd, sizeof g_wd, "{\"ok\":false,\"code\":\"unreachable\",\"stage\":\"timeout\",\"error\":"
				  "\"GitHub did not answer within %u s\"}\n", secs);
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = wd_fire;
	sigaction(SIGALRM, &sa, NULL);
	alarm(secs);
}

/* ------------------------------------------------------------------------------------------- files */
struct cfg { char client_id[64], repo[128]; };
static bool cfg_read(struct cfg *c)
{
	char url[256];
	omng_release_get(gh_p(OMNG_RELEASE), "PETERPON_GH_CLIENT_ID", c->client_id, sizeof c->client_id);
	omng_release_get(gh_p(OMNG_RELEASE), "PETERPON_REPO_URL", url, sizeof url);
	bool idok = c->client_id[0] && strlen(c->client_id) < 40;
	for (const char *p = c->client_id; *p; p++)
		if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9'))) idok = false;
	if (!idok) c->client_id[0] = 0;
	if (!gh_repo_from_url(url, c->repo, sizeof c->repo)) c->repo[0] = 0;
	return c->client_id[0] && c->repo[0];
}

/* the token file: line 1 the token, line 2 the GitHub account (may be empty), line 3 the scopes GitHub granted */
struct tok { char token[256], account[64], scopes[96]; };
static bool tok_read(struct tok *t)
{
	char b[512];
	memset(t, 0, sizeof *t);
	long n = io_read_file(gh_p(OMNG_GH_TOKEN), b, sizeof b);
	bool ok = false;
	if (n > 0) {
		char *l2 = strchr(b, '\n');
		if (l2) {
			*l2++ = 0;
			char *l3 = strchr(l2, '\n');
			if (l3) { *l3++ = 0; l3[strcspn(l3, "\n")] = 0; strlcpy(t->scopes, l3, sizeof t->scopes); }
			strlcpy(t->account, l2, sizeof t->account);
		}
		if (gh_token_ok(b)) { strlcpy(t->token, b, sizeof t->token); ok = true; }
	}
	explicit_bzero(b, sizeof b);
	if (!ok) memset(t, 0, sizeof *t);
	return ok;
}

static int tok_write(const char *token, const char *account, const char *scopes)
{
	char b[512];
	int n = snprintf(b, sizeof b, "%s\n%s\n%s\n", token, account, scopes);
	if (n <= 0 || (u32)n >= sizeof b) { explicit_bzero(b, sizeof b); return -E2BIG; }
	int r = io_replace_file(gh_p(OMNG_GH_TOKEN), b, (size_t)n, 0600);
	explicit_bzero(b, sizeof b);
	return r;
}

static bool tok_forget(void)
{
	return unlink(gh_p(OMNG_GH_TOKEN)) == 0;
}

/* the pending login (JSON, 0600): device_code, user_code, verification_uri, interval, expires_ms, next_ms (monotonic) */
struct pend { char device_code[128], user_code[24], uri[128]; s64 interval, expires_ms, next_ms; };
static bool pend_read(struct pend *p)
{
	char b[1024];
	memset(p, 0, sizeof *p);
	long n = io_read_file(gh_p(OMNG_GH_PENDING), b, sizeof b);
	if (n <= 0) return false;
	struct jv d = jv_at(b, b + n);
	bool ok = d.n && jv_get_str(d, "device_code", p->device_code, sizeof p->device_code) &&
		  jv_get_str(d, "user_code", p->user_code, sizeof p->user_code) && jv_get_str(d, "verification_uri", p->uri, sizeof p->uri);
	p->interval = jv_get_s64(d, "interval", 5);
	p->expires_ms = jv_get_s64(d, "expires_ms", 0);
	p->next_ms = jv_get_s64(d, "next_ms", 0);
	explicit_bzero(b, sizeof b);
	return ok && p->interval > 0;
}

static int pend_write(const struct pend *p)
{
	char b[1024];
	strbuf sb;
	sb_init(&sb, b, sizeof b);
	sb_puts(&sb, "{\"device_code\":");
	omng_json_str(&sb, p->device_code);
	sb_puts(&sb, ",\"user_code\":");
	omng_json_str(&sb, p->user_code);
	sb_puts(&sb, ",\"verification_uri\":");
	omng_json_str(&sb, p->uri);
	sb_printf(&sb, ",\"interval\":%lld,\"expires_ms\":%lld,\"next_ms\":%lld}\n", (long long)p->interval, (long long)p->expires_ms,
		  (long long)p->next_ms);
	int r = sb.overflow ? -E2BIG : io_replace_file(gh_p(OMNG_GH_PENDING), b, sb.len, 0600);
	explicit_bzero(b, sizeof b);
	return r;
}

static void pend_forget(void)
{
	unlink(gh_p(OMNG_GH_PENDING));
}

/* one gh_issue at a time changes the login (two pages polling at once must not both store) */
static int g_lock = -1;
static bool lock_take(void)
{
	g_lock = open(gh_p(OMNG_GH_LOCK), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	return g_lock >= 0 && io_flock_timeout(g_lock, LOCK_EX, 20000) == 0;
}

/* ------------------------------------------------------------------------------------------- THE JOB (TASKS #777 R2) */
/* one send at a time for the whole module (LuCI and the agent alike): the lock is held for the whole send, by this process or —
 * --detach — by the child that inherited it; the state file says what runs and, at the end, its answer */
static int g_job_fd = -1;
static bool g_job_active;
static char g_job_action[16];
static u64 g_job_started;

static void job_state_write(const char *answer, u32 n)
{
	static char b[160 * 1024];
	strbuf sb;
	sb_init(&sb, b, sizeof b);
	sb_puts(&sb, "{\"action\":");
	omng_json_str(&sb, g_job_action);
	sb_printf(&sb, ",\"started_ms\":%llu,\"result\":", (unsigned long long)g_job_started);
	if (answer) sb_putn(&sb, answer, n); else sb_puts(&sb, "null");
	sb_puts(&sb, "}\n");
	if (!sb.overflow) io_replace_file(gh_p(OMNG_GH_JOB), b, sb.len, 0600);
}

static void job_record(const char *answer, u32 n)
{
	if (!g_job_active) return;
	g_job_active = false;
	g_wd_state_n = 0;
	job_state_write(answer, n);
}

/* take the job (fd < 0) or adopt the lock a --detach parent handed down (fd >= 0): false = another send runs */
static bool job_begin(const char *action, int fd)
{
	if (fd < 0) {
		fd = open(gh_p(OMNG_GH_JOB_LOCK), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
		if (fd < 0 || io_flock_timeout(fd, LOCK_EX, 2000)) { if (fd >= 0) close(fd); return false; }
	} else if (flock(fd, LOCK_EX | LOCK_NB)) {
		return false;                                      /* not the lock this process was handed */
	}
	g_job_fd = fd;
	g_job_active = true;
	strlcpy(g_job_action, action, sizeof g_job_action);
	g_job_started = mono_ms();
	job_state_write(NULL, 0);
	/* the watchdog's answer as this job's result */
	static char st[512];
	strbuf sb;
	sb_init(&sb, st, sizeof st);
	sb_printf(&sb, "{\"action\":\"%s\",\"started_ms\":%llu,\"result\":", g_job_action, (unsigned long long)g_job_started);
	sb_putn(&sb, g_wd, g_wd_n ? (u32)g_wd_n - 1 : 0);
	sb_puts(&sb, "}\n");
	if (g_wd_n && !sb.overflow) {
		memcpy(g_wd_state, st, sb.len);
		g_wd_state_n = sb.len;
		snprintf(g_wd_path, sizeof g_wd_path, "%s", gh_p(OMNG_GH_JOB));
		snprintf(g_wd_tmp, sizeof g_wd_tmp, "%s.tmp", g_wd_path);
	}
	return true;
}

/* job {running, action, result}: running = the lock is held; a state with no answer and no holder = a send that stopped */
static void put_job(void)
{
	int fd = open(gh_p(OMNG_GH_JOB_LOCK), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	bool running = fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) != 0;
	if (fd >= 0) close(fd);                                    /* releases it when this test took it */
	static char b[160 * 1024];
	long n = io_read_file(gh_p(OMNG_GH_JOB), b, sizeof b);
	struct jv d = n > 0 ? jv_at(b, b + n) : (struct jv){ NULL, 0 }, res;
	char action[16] = "";
	if (d.n) jv_get_str(d, "action", action, sizeof action);
	sb_printf(&g_o, ",\"job\":{\"running\":%s,\"action\":", running ? "true" : "false");
	if (action[0]) omng_json_str(&g_o, action); else sb_puts(&g_o, "null");
	sb_puts(&g_o, ",\"result\":");
	if (d.n && jv_get(d, "result", &res) && res.n && res.p[0] == '{') jv_put(&g_o, res);
	else if (action[0] && !running)
		sb_puts(&g_o, "{\"ok\":false,\"code\":\"stopped\",\"error\":\"the send stopped before it finished: send again\"}");
	else sb_puts(&g_o, "null");
	sb_putc(&g_o, '}');
}

/* --detach: the job runs in a child of its own session that inherits the held lock and reads its input from OMNG_GH_JOB_IN;
 * this process answers at once and never records the job (the child does) */
static const char NOSTART[] = "{\"ok\":false,\"code\":\"failed\",\"error\":\"the send could not start\"}";
static int job_detach(const char *self, const char *verb, const char *in, u32 n)
{
	if (io_replace_file(gh_p(OMNG_GH_JOB_IN), in, n, 0600)) {
		job_record(NOSTART, sizeof NOSTART - 1);
		return refuse(GH_FAILED, "failed", "the send's input could not be stored");
	}
	char fdarg[16];
	snprintf(fdarg, sizeof fdarg, "%d", g_job_fd);
	const char *av[] = { self, verb, "--input", gh_p(OMNG_GH_JOB_IN), "--job-fd", fdarg, NULL };
	const struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	const struct proc_opt opt = { true, &g_job_fd, 1 };
	int pid = proc_spawn(av, (const char *const *)environ, &io, &opt);
	if (pid < 0) {
		unlink(gh_p(OMNG_GH_JOB_IN));
		job_record(NOSTART, sizeof NOSTART - 1);
		return refuse(GH_FAILED, "failed", "the send could not start (%s)", strerror(-pid));
	}
	g_job_active = false;                                      /* the child holds the job now */
	g_wd_state_n = 0;
	head(true, "started");
	sb_printf(&g_o, ",\"started\":true,\"action\":\"%s\"", verb);
	return done(GH_OK);
}

/* ------------------------------------------------------------------------------------------- GitHub's answers */
static char g_rbuf[64 * 1024];

static void resp_init(struct gh_resp *r)
{
	memset(r, 0, sizeof *r);
	r->body = g_rbuf;
	r->cap = sizeof g_rbuf;
}

/* "key":"value" — the FIRST occurrence in a (possibly cut) answer: a gist's own id and html_url come before its files */
static bool first_str(const char *b, const char *key, char *out, u32 cap)
{
	char pat[48];
	snprintf(pat, sizeof pat, "\"%s\":", key);
	const char *p = strstr(b, pat);
	if (!p) return false;
	p += strlen(pat);
	while (*p == ' ') p++;
	struct jv v = jv_at(p, p + strlen(p));
	return v.n && jv_str(v, out, cap);
}

/* GitHub's own message for a refusal ({"message":…}), cut to one line */
static void gh_message(const struct gh_resp *r, char *out, u32 cap)
{
	char m[200] = "";
	out[0] = 0;
	struct jv d = jv_at(r->body, r->body + r->len);
	if (d.n) jv_get_str(d, "message", m, sizeof m);
	strbuf sb;
	sb_init(&sb, out, cap);
	gh_line(&sb, m, 160);
}

static int unreachable(const struct gh_resp *r)
{
	snprintf(g_err, sizeof g_err, "%s", r->why[0] ? r->why : "GitHub cannot be reached");
	head(false, "unreachable");
	put_str("stage", gh_stage_name(r->stage));
	sb_puts(&g_o, ",\"error\":");
	omng_json_str(&g_o, g_err);
	return done(GH_UNREACHABLE);
}

/* ------------------------------------------------------------------------------------------- status / reachable / logout */
static int cmd_status(void)
{
	struct cfg c;
	struct tok t;
	struct pend p;
	bool cfg_ok = cfg_read(&c), in = tok_read(&t), pending = pend_read(&p);
	u64 now = mono_ms();
	if (pending && (u64)p.expires_ms <= now) { pend_forget(); pending = false; }
	head(true, "status");
	sb_printf(&g_o, ",\"configured\":%s,\"logged_in\":%s", cfg_ok ? "true" : "false", in ? "true" : "false");
	put_str("account", in ? t.account : NULL);
	put_str("repo", c.repo);
	sb_puts(&g_o, ",\"login\":");
	if (pending) {
		sb_puts(&g_o, "{\"user_code\":");
		omng_json_str(&g_o, p.user_code);
		sb_puts(&g_o, ",\"verification_uri\":");
		omng_json_str(&g_o, p.uri);
		sb_printf(&g_o, ",\"expires_in_s\":%llu,\"interval_s\":%lld}", (unsigned long long)(((u64)p.expires_ms - now) / 1000u),
			  (long long)p.interval);
	} else sb_puts(&g_o, "null");
	if (c.client_id[0]) sb_printf(&g_o, ",\"revoke_url\":\"https://github.com/settings/connections/applications/%s\"", c.client_id);
	else sb_puts(&g_o, ",\"revoke_url\":null");
	put_str("scopes", GH_SCOPES);
	put_job();
	explicit_bzero(&t, sizeof t);
	explicit_bzero(&p, sizeof p);
	return done(GH_OK);
}

static int cmd_consent(void)
{
	head(true, "consent");
	put_str("text", GH_CONSENT_TEXT);
	return done(GH_OK);
}

static int cmd_reachable(u32 timeout_s)
{
	struct gh_resp r;
	resp_init(&r);
	u64 t0 = mono_ms();
	int rc = gh_reachable(&r, timeout_s * 1000u);
	head(true, "reachable");
	sb_printf(&g_o, ",\"reachable\":%s,\"ms\":%llu", rc == 0 ? "true" : "false", (unsigned long long)(mono_ms() - t0));
	if (rc) {
		put_str("stage", gh_stage_name(r.stage));
		put_str("why", r.why);
	}
	return done(GH_OK);
}

static int cmd_logout(void)
{
	struct cfg c;
	cfg_read(&c);
	if (!lock_take()) return refuse(GH_FAILED, "busy", "another gh_issue holds the login: try again");
	bool was = tok_forget();
	pend_forget();
	head(true, "logged-out");
	sb_printf(&g_o, ",\"was_logged_in\":%s", was ? "true" : "false");
	if (c.client_id[0]) sb_printf(&g_o, ",\"revoke_url\":\"https://github.com/settings/connections/applications/%s\"", c.client_id);
	else sb_puts(&g_o, ",\"revoke_url\":null");
	put_str("revoke_how", REVOKE_HOW);
	return done(GH_OK);
}

/* ------------------------------------------------------------------------------------------- the device flow */
static int cmd_login_start(void)
{
	struct cfg c;
	if (!cfg_read(&c)) return refuse(GH_FAILED, "not-configured", "this firmware was built without a GitHub client ID or repository");
	if (!lock_take()) return refuse(GH_FAILED, "busy", "another gh_issue holds the login: try again");
	char form[256];
	strbuf fb;
	sb_init(&fb, form, sizeof form);
	sb_puts(&fb, "client_id=");
	gh_urlenc(&fb, c.client_id, (u32)strlen(c.client_id));
	sb_puts(&fb, "&scope=");
	gh_urlenc(&fb, GH_SCOPES, (u32)strlen(GH_SCOPES));
	struct gh_piece pc = { fb.buf, fb.len, -1, 0, 0 };
	struct gh_body b = { &pc, 1 };
	struct gh_resp r;
	resp_init(&r);
	if (gh_https("POST", GH_WEB, "/login/device/code", NULL, true, &b, &r, 15000)) return unreachable(&r);
	struct jv d = jv_at(r.body, r.body + r.len);
	struct pend p;
	memset(&p, 0, sizeof p);
	char err[64] = "";
	if (d.n) jv_get_str(d, "error", err, sizeof err);
	if (r.status != 200 || err[0] || !jv_get_str(d, "device_code", p.device_code, sizeof p.device_code) ||
	    !jv_get_str(d, "user_code", p.user_code, sizeof p.user_code) || !jv_get_str(d, "verification_uri", p.uri, sizeof p.uri)) {
		char m[200];
		gh_message(&r, m, sizeof m);
		return refuse(GH_FAILED, "login-failed", "GitHub refused to start a login (HTTP %d%s%s%s%s)", r.status, err[0] ? ", " : "",
			      err, m[0] ? ": " : "", m);
	}
	if (!gh_user_code_ok(p.user_code) || !gh_verify_uri_ok(p.uri) || !p.device_code[0])
		return refuse(GH_FAILED, "login-failed", "GitHub's answer to the login is not in the expected form");
	s64 exp = jv_get_s64(d, "expires_in", 900), iv = jv_get_s64(d, "interval", 5);
	if (exp < 60 || exp > 3600) exp = 900;
	if (iv < 1 || iv > 120) iv = 5;
	u64 now = mono_ms();
	p.interval = iv;
	p.expires_ms = (s64)(now + (u64)exp * 1000u);
	p.next_ms = (s64)(now + (u64)iv * 1000u);
	if (pend_write(&p)) return refuse(GH_FAILED, "failed", "the pending login could not be stored");
	head(true, "login-pending");
	put_str("user_code", p.user_code);
	put_str("verification_uri", p.uri);
	sb_printf(&g_o, ",\"expires_in_s\":%lld,\"interval_s\":%lld,\"wait_s\":%lld", (long long)exp, (long long)iv, (long long)iv);
	explicit_bzero(&p, sizeof p);
	return done(GH_OK);
}

static int pending_answer(const struct pend *p, u64 now)
{
	head(true, "login-pending");
	put_str("user_code", p->user_code);
	put_str("verification_uri", p->uri);
	u64 wait = (u64)p->next_ms > now ? ((u64)p->next_ms - now + 999u) / 1000u : 0;
	sb_printf(&g_o, ",\"expires_in_s\":%llu,\"interval_s\":%lld,\"wait_s\":%llu",
		  (unsigned long long)(((u64)p->expires_ms - now) / 1000u), (long long)p->interval, (unsigned long long)wait);
	return done(GH_OK);
}

static int cmd_login_poll(void)
{
	struct cfg c;
	struct pend p;
	if (!cfg_read(&c)) return refuse(GH_FAILED, "not-configured", "this firmware was built without a GitHub client ID or repository");
	if (!lock_take()) return refuse(GH_FAILED, "busy", "another gh_issue holds the login: try again");
	if (!pend_read(&p)) {
		struct tok t;
		if (tok_read(&t)) {
			head(true, "logged-in");
			put_str("account", t.account);
			explicit_bzero(&t, sizeof t);
			return done(GH_OK);
		}
		return refuse(GH_FAILED, "no-login", "no login is waiting: start one");
	}
	u64 now = mono_ms();
	if ((u64)p.expires_ms <= now) {
		pend_forget();
		return refuse(GH_FAILED, "login-expired", "the code expired before it was entered on GitHub: start the login again");
	}
	if ((u64)p.next_ms > now) return pending_answer(&p, now);     /* GitHub's interval: no request before it */

	char form[512];
	strbuf fb;
	sb_init(&fb, form, sizeof form);
	sb_puts(&fb, "client_id=");
	gh_urlenc(&fb, c.client_id, (u32)strlen(c.client_id));
	sb_puts(&fb, "&device_code=");
	gh_urlenc(&fb, p.device_code, (u32)strlen(p.device_code));
	sb_puts(&fb, "&grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code");
	struct gh_piece pc = { fb.buf, fb.len, -1, 0, 0 };
	struct gh_body b = { &pc, 1 };
	struct gh_resp r;
	resp_init(&r);
	int hr = gh_https("POST", GH_WEB, "/login/oauth/access_token", NULL, true, &b, &r, 15000);
	explicit_bzero(form, sizeof form);
	if (hr) return unreachable(&r);
	struct jv d = jv_at(r.body, r.body + r.len);
	char err[64] = "", token[256] = "", ttype[32] = "", scope[96] = "";
	s64 iv = 0;
	if (d.n) {
		jv_get_str(d, "error", err, sizeof err);
		jv_get_str(d, "access_token", token, sizeof token);
		jv_get_str(d, "token_type", ttype, sizeof ttype);
		jv_get_str(d, "scope", scope, sizeof scope);
		iv = jv_get_s64(d, "interval", 0);
	}
	explicit_bzero(r.body, r.cap);                    /* the answer held the token: gone before anything else runs */
	now = mono_ms();
	if (!strcmp(err, "authorization_pending") || !strcmp(err, "slow_down")) {
		if (!strcmp(err, "slow_down")) {
			p.interval = (iv > p.interval && iv <= 300) ? iv : p.interval + 5;   /* RFC 8628 §3.5: +5 s unless told */
		}
		p.next_ms = (s64)(now + (u64)p.interval * 1000u);
		if (pend_write(&p)) return refuse(GH_FAILED, "failed", "the pending login could not be stored");
		return pending_answer(&p, now);
	}
	if (err[0] || r.status != 200 || !token[0]) {
		pend_forget();
		if (!strcmp(err, "expired_token"))
			return refuse(GH_FAILED, "login-expired", "the code expired before it was entered on GitHub: start the login again");
		if (!strcmp(err, "access_denied"))
			return refuse(GH_FAILED, "login-denied", "the login was cancelled on GitHub");
		return refuse(GH_FAILED, "login-failed", "GitHub refused the login (HTTP %d%s%s)", r.status, err[0] ? ", " : "", err);
	}
	if (strcasecmp(ttype, "bearer") || !gh_token_ok(token)) {
		explicit_bzero(token, sizeof token);
		pend_forget();
		return refuse(GH_FAILED, "login-failed", "GitHub's token is not in the expected form: start the login again");
	}
	if (!gh_scopes_ok(scope)) {
		explicit_bzero(token, sizeof token);
		pend_forget();
		return refuse(GH_FAILED, "login-failed", "GitHub granted \"%s\", not the two permissions this needs (public_repo, gist)", scope);
	}
	/* the account's name, for the page ("logged in as"): optional */
	char account[64] = "";
	resp_init(&r);
	if (!gh_https("GET", GH_API, "/user", token, false, NULL, &r, 15000) && r.status == 200) {
		char a[64] = "";
		struct jv u = jv_at(r.body, r.body + r.len);
		if (u.n && jv_get_str(u, "login", a, sizeof a) && strlen(a) <= 39) {
			bool ok = true;
			for (const char *q = a; *q; q++) if (!((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') || (*q >= '0' && *q <= '9') || *q == '-')) ok = false;
			if (ok) strlcpy(account, a, sizeof account);
		}
	}
	int w = tok_write(token, account, scope);
	explicit_bzero(token, sizeof token);
	pend_forget();
	if (w) return refuse(GH_FAILED, "failed", "the login could not be stored (%s)", strerror(-w));
	head(true, "logged-in");
	put_str("account", account);
	return done(GH_OK);
}

/* ------------------------------------------------------------------------------------------- the module and its report */
static void module_read(struct gh_module *m, const struct cfg *c)
{
	memset(m, 0, sizeof *m);
	omng_release_get(gh_p(OMNG_RELEASE), "PETERPON_REVISION", m->rev, sizeof m->rev);
	omng_release_get(gh_p(OMNG_RELEASE), "PETERPON_BUILD_DATE", m->built, sizeof m->built);
	strlcpy(m->repo, c->repo, sizeof m->repo);
	/* the board as `omng stick_id` identifies it (W1135: the one DTB names every stick "Huawei MA5671A"), else the DTB's model */
	struct stat st;
	if (!gh_root()[0] && !stat(OMNG_PROGRAM_PATH, &st)) {
		static char sid[16 * 1024];
		const char *av[] = { OMNG_PROGRAM_PATH, "stick_id", "--json", NULL };
		int status = 0;
		bool trunc = false;
		long n = proc_capture_ex(av, NULL, PROC_NULL, sid, sizeof sid, 15000, &status, &trunc);
		struct jv d = n > 0 && !trunc && status == 0 ? jv_at(sid, sid + n) : (struct jv){ NULL, 0 };
		if (d.n && !jv_get_str(d, "stick_id.board.model", m->board, sizeof m->board))
			jv_get_str(d, "stick_id.board.name", m->board, sizeof m->board);
	}
	if (!m->board[0] && io_read_file(gh_p("/tmp/sysinfo/model"), m->board, sizeof m->board) > 0)
		m->board[strcspn(m->board, "\n")] = 0;
}

static bool pid_alive(s64 pid)
{
	char p[32];
	struct stat st;
	snprintf(p, sizeof p, "/proc/%lld", (long long)pid);
	return pid > 0 && !stat(p, &st);
}

/* ⛔ THE report rule (D12/D38): only a pack the logger made WITHOUT the owner's consent to personal data goes to GitHub — judged
 * by the ARCHIVE'S OWN BYTES (omng_report.h, report_get). The running logger's flag below is NOT that judge: it only spares a
 * logger recording with consent a pack the judge would refuse (and says at once what to do) */
static bool logger_no_consent(struct jv d)
{
	return d.n && jv_get_s64(d, "personal", -1) == 0;
}

static char g_pw[64 * 1024];
static char g_index[256 * 1024];                         /* the report's own INDEX.txt (report_get: from the bytes sent) */
static struct jv pw_doc(void)
{
	long n = io_read_file(gh_p(OMNG_PONWATCH_DOC), g_pw, sizeof g_pw);
	return n > 0 ? jv_at(g_pw, g_pw + n) : (struct jv){ NULL, 0 };
}

/* the logger's no-consent report: packed now (SIGUSR1, then wait for pack_seq to move) unless no_pack; r says what it got. The
 * pack's path in *path, its descriptor in *fd (open, the caller closes), its INDEX.txt in index (NUL-terminated, r->index_bytes).
 * ⛔ WHAT GOES IS JUDGED BY ITS OWN BYTES (omng_report.h): the archive's INDEX.txt is read from the SAME descriptor, in the SAME
 * pass, that gives the digest and later the upload — no second open by path, so no file swapped in between can be sent or judged
 * in another's place — and only one whose INDEX.txt says it was made without personal data is kept.
 * ⛔ ASKED FOR A NEW REPORT, NONE CAME (the wait ran out): nothing is sent — never an older file in its place. Only a report the
 * logger finished AFTER this asked (pack_seq moved) can follow a consent change the owner made before sending; an older file may
 * predate it. A preview / no_pack takes the file there is, judged the same way, and says fresh:false. */
static void report_get(const struct gh_input *in, u32 wait_s, struct gh_report *r, char *path, u32 pcap, int *fd, char *index, u32 icap)
{
	memset(r, 0, sizeof *r);
	*fd = -1;
	path[0] = 0;
	index[0] = 0;
	struct jv d = pw_doc();
	s64 pid = d.n ? jv_get_s64(d, "pid", 0) : 0, seq0 = d.n ? jv_get_s64(d, "pack_seq", -1) : -1;
	if (!d.n || !pid_alive(pid)) {
		snprintf(r->note, sizeof r->note, "the PON logger is not running, so there is no report: start it on the PON Logger page");
		return;
	}
	if (!logger_no_consent(d)) {
		snprintf(r->note, sizeof r->note, "the logger includes personal data (PON Logger: Include personal data), and such a "
			 "report never goes to GitHub: switch that off, Save, and send again");
		return;
	}
	if (!in->no_pack) {
		if (!gh_root()[0]) kill((pid_t)pid, SIGUSR1);
		u64 t_end = mono_ms() + (u64)wait_s * 1000u;
		while (mono_ms() < t_end) {
			mono_sleep_ms(500);
			d = pw_doc();
			/* a pack of the logger this asked: the same pid (a restarted logger counts from 0 again) */
			if (d.n && jv_get_s64(d, "pid", 0) == pid && jv_get_s64(d, "pack_seq", -1) != seq0 && seq0 >= 0) { r->fresh = true; break; }
		}
		if (!r->fresh) {
			snprintf(r->note, sizeof r->note, "the logger has not finished a new report yet (it was asked %u s ago), and an "
				 "older one is not sent in its place: send again in a minute", wait_s);
			return;
		}
		d = pw_doc();
	}
	char pk[200] = "";
	if (!jv_get_str(d, "pack_file", pk, sizeof pk) || !pk[0]) strlcpy(pk, OMNG_PONWATCH_PACK, sizeof pk);
	strlcpy(path, gh_p(pk), pcap);
	int f = open(path, O_RDONLY | O_CLOEXEC);
	struct stat st;
	if (f < 0 || fstat(f, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0) {
		if (f >= 0) close(f);
		snprintf(r->note, sizeof r->note, "the logger has not made a report yet: wait a minute and send again");
		return;
	}
	if ((u64)st.st_size > GH_REPORT_MAX) {
		close(f);
		snprintf(r->note, sizeof r->note, "the report (%lld bytes) is larger than a gist takes (%u): it can be attached to the issue on GitHub by hand",
			 (long long)st.st_size, GH_REPORT_MAX);
		return;
	}
	/* size, digest and the archive's own INDEX.txt from ONE descriptor in ONE pass: they describe the bytes that will be sent */
	struct sha256 h;
	struct omng_rep_judge jg;
	static u8 buf[16 * 1024];
	u8 dg[SHA256_LEN];
	sha256_init(&h);
	omng_rep_judge_init(&jg, index, icap);
	long total = 0, n;
	while ((n = io_read_full(f, buf, sizeof buf)) > 0) {
		sha256_update(&h, buf, (size_t)n);
		omng_rep_judge_feed(&jg, buf, (size_t)n);         /* the same bytes: the judge never opens the path */
		total += n;
	}
	sha256_final(&h, dg);
	int says = omng_rep_judge_end(&jg);
	if (n < 0 || total != (long)st.st_size) {
		close(f);
		index[0] = 0;
		snprintf(r->note, sizeof r->note, "the report changed while it was read: send again");
		return;
	}
	if (says != OMNG_REP_MASKED) {
		/* (the logger runs without consent here — checked above — and replaces such a file with one without personal data) */
		close(f);
		index[0] = 0;
		snprintf(r->note, sizeof r->note, "the report %s, so it was left out: send again in a minute", omng_rep_why(says));
		return;
	}
	for (u32 i = 0; i < SHA256_LEN; i++) snprintf(r->sha256 + 2 * i, 3, "%02x", dg[i]);
	strlcpy(r->says, OMNG_REPORT_PD_MASKED, sizeof r->says);
	r->index_bytes = jg.itrunc ? 0 : (long)jg.ilen;              /* (longer than the buffer: the gist goes without it) */
	r->bytes = total;
	r->parts = (u32)((total + GH_PART_RAW - 1) / GH_PART_RAW);
	r->have = true;
	*fd = f;
}

/* ------------------------------------------------------------------------------------------- submit / fallback */
static char g_in[160 * 1024];
static u32 g_in_n;
static struct gh_input g_input;

static const char *input_read(const char *src)
{
	long n;
	if (!strcmp(src, "-")) {
		n = io_read_full(0, g_in, sizeof g_in - 1);
		if (n >= (long)sizeof g_in - 1) return "the input is larger than 160 KiB";
	} else {
		n = io_read_file(src, g_in, sizeof g_in);
		if (n == -EFBIG) return "the input is larger than 160 KiB";
	}
	if (n <= 0) return "the input cannot be read";
	g_in[n] = 0;
	g_in_n = (u32)n;
	return gh_input_parse(g_in, (u32)n, &g_input);
}

static void put_report(const struct gh_report *r, const char *path)
{
	sb_puts(&g_o, ",\"report\":");
	if (r->have) {
		sb_printf(&g_o, "{\"bytes\":%ld,\"sha256\":\"%s\",\"fresh\":%s,\"parts\":%u,\"path\":", r->bytes, r->sha256,
			  r->fresh ? "true" : "false", r->parts);
		omng_json_str(&g_o, path + strlen(gh_root()));
		/* what the archive's own INDEX.txt says (report_get keeps only an archive that says it was made without consent) */
		sb_printf(&g_o, ",\"personal\":%s,\"personal_data\":", strcmp(r->says, OMNG_REPORT_PD_MASKED) ? "true" : "false");
		omng_json_str(&g_o, r->says);
		sb_putc(&g_o, '}');
	} else sb_puts(&g_o, "null");
	put_str("report_note", r->have ? NULL : r->note);
}

/* THE RETRY GUARD: the same kind + words posted again within 10 minutes (a double click, an HTTP call that timed out and was
 * repeated) answers the first post instead of making a second issue */
#define LAST_WINDOW_MS (10u * 60u * 1000u)
static void words_hash(const struct gh_input *in, char hex[65])
{
	struct sha256 h;
	u8 d[SHA256_LEN];
	sha256_init(&h);
	sha256_update(&h, in->kind, strlen(in->kind));
	sha256_update(&h, "\n", 1);
	sha256_update(&h, in->comment, strlen(in->comment));
	sha256_final(&h, d);
	for (u32 i = 0; i < SHA256_LEN; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
}

static bool last_same(const char *hash, char *issue, u32 icap, s64 *number, char *gist, u32 gcap)
{
	char b[1024], h[80] = "";
	long n = io_read_file(gh_p(OMNG_GH_LAST), b, sizeof b);
	if (n <= 0) return false;
	struct jv d = jv_at(b, b + n);
	if (!d.n || !jv_get_str(d, "hash", h, sizeof h) || strcmp(h, hash)) return false;
	s64 at = jv_get_s64(d, "at_ms", 0);
	u64 now = mono_ms();
	if (at <= 0 || (u64)at > now || now - (u64)at > LAST_WINDOW_MS) return false;
	issue[0] = gist[0] = 0;
	jv_get_str(d, "issue", issue, icap);
	jv_get_str(d, "gist", gist, gcap);
	*number = jv_get_s64(d, "number", 0);
	return issue[0] != 0;
}

static void last_write(const char *hash, const char *issue, s64 number, const char *gist)
{
	char b[1024];
	strbuf sb;
	sb_init(&sb, b, sizeof b);
	sb_printf(&sb, "{\"hash\":\"%s\",\"issue\":", hash);
	omng_json_str(&sb, issue);
	sb_printf(&sb, ",\"number\":%lld,\"gist\":", (long long)number);
	if (gist && gist[0]) omng_json_str(&sb, gist); else sb_puts(&sb, "null");
	sb_printf(&sb, ",\"at_ms\":%llu}\n", (unsigned long long)mono_ms());
	if (!sb.overflow) io_replace_file(gh_p(OMNG_GH_LAST), b, sb.len, 0600);
}

/* the by-hand route's members (no braces): new_issue_url, url_bytes, body_cut, how — `fallback` answers them at its top level,
 * the dry run inside "fallback":{…} */
static bool put_fallback(const struct gh_input *in, const struct gh_module *m, const struct gh_report *rep)
{
	static char url[GH_URL_MAX + 512];
	strbuf ub;
	sb_init(&ub, url, sizeof url);
	bool cut = false;
	if (!gh_fallback_url(&ub, in, m, &cut)) return false;
	sb_puts(&g_o, "\"new_issue_url\":");
	omng_json_str(&g_o, url);
	sb_printf(&g_o, ",\"url_bytes\":%u,\"body_cut\":%s", ub.len, cut ? "true" : "false");
	put_str("how", in->report && rep->have
		? "Open the link in a browser signed in to GitHub. Drag the downloaded report (pon_report.tgz) into the issue's text box. "
		  "The line details stay out of the issue: to share them, paste them into a secret gist (gist.github.com, Create secret "
		  "gist) and add its link to the issue."
		: "Open the link in a browser signed in to GitHub. The line details stay out of the issue: to share them, paste them into "
		  "a secret gist (gist.github.com, Create secret gist) and add its link to the issue.");
	return true;
}

/* a gist file member: "NAME":{"content":"<text>"} */
static void gist_member(strbuf *sb, bool first, const char *name, const char *text, u32 n)
{
	if (!first) sb_putc(sb, ',');
	omng_json_str(sb, name);
	sb_puts(sb, ":{\"content\":");
	omng_json_strn(sb, text, n);
	sb_putc(sb, '}');
}

static int cmd_submit(const char *self, const char *src, bool dry, bool detach, int job_fd)
{
	const char *bad = input_read(src);
	if (job_fd >= 0) unlink(gh_p(OMNG_GH_JOB_IN));             /* a detached job's copy: read once */
	if (bad) return refuse(GH_USAGE, "bad-input", "%s", bad);
	struct gh_input *in = &g_input;
	if (dry) in->no_pack = true;                       /* a preview reads the logger's latest pack: it never asks for a new one */
	struct cfg c;
	if (!cfg_read(&c)) return refuse(GH_FAILED, "not-configured", "this firmware was built without a GitHub client ID or repository");
	if (!dry && !in->consent)
		return refuse(GH_CONSENT, "consent-missing", "the owner's consent is missing: the issue is public and the gist is readable "
			      "by anyone with its link (consent:true)");
	struct tok t;
	if (!dry && !tok_read(&t)) return refuse(GH_NO_LOGIN, "not-logged-in", "the module is not logged in to GitHub: log in first");
	char whash[65];
	words_hash(in, whash);
	if (!dry) {
		char li[200], lg[200];
		s64 ln = 0;
		if (!job_begin("submit", job_fd)) {
			explicit_bzero(&t, sizeof t);
			return refuse(GH_FAILED, "busy", "another report is being sent: wait for it to finish");
		}
		if (detach) {
			explicit_bzero(&t, sizeof t);
			return job_detach(self, "submit", g_in, g_in_n);
		}
		if (last_same(whash, li, sizeof li, &ln, lg, sizeof lg)) {
			explicit_bzero(&t, sizeof t);
			head(true, "already-posted");
			sb_puts(&g_o, ",\"issue\":{\"url\":");
			omng_json_str(&g_o, li);
			sb_printf(&g_o, ",\"number\":%lld}", (long long)ln);
			sb_puts(&g_o, ",\"gist\":");
			if (lg[0]) { sb_puts(&g_o, "{\"url\":"); omng_json_str(&g_o, lg); sb_puts(&g_o, ",\"public\":false}"); }
			else sb_puts(&g_o, "null");
			sb_puts(&g_o, ",\"report\":null");
			return done(GH_OK);
		}
	}
	struct gh_module m;
	module_read(&m, &c);
	u32 wait_s = 12;
	{
		struct jv d = jv_at(g_in, g_in + strlen(g_in));
		s64 w = d.n ? jv_get_s64(d, "wait_s", 12) : 12;
		wait_s = (u32)(w < 0 ? 0 : w > 60 ? 60 : w);
	}
	struct gh_report rep;
	char rpath[512] = "";
	int rfd = -1;
	memset(&rep, 0, sizeof rep);
	if (in->report) report_get(in, dry ? 0 : wait_s, &rep, rpath, sizeof rpath, &rfd, g_index, sizeof g_index);
	else snprintf(rep.note, sizeof rep.note, "left out by the owner");
	long nidx = rep.have ? rep.index_bytes : 0;
	bool gist = rep.have || gh_details_any(in) || in->extra_name[0];

	/* the gist: README.md, details.json, INDEX.txt, the extra file, then the report in parts streamed from its file */
	static char readme[16 * 1024], details[4 * 1024];
	strbuf rb, db;
	sb_init(&rb, readme, sizeof readme);
	sb_init(&db, details, sizeof details);
	gh_gist_readme(&rb, in, &m, &rep);
	gh_gist_details(&db, in, &m, &rep);
	u32 jcap = 64u * 1024u + (u32)nidx * 6u + (u32)strlen(in->extra) * 6u;
	char *jhead = malloc(jcap);
	if (!jhead) { if (rfd >= 0) close(rfd); return refuse(GH_FAILED, "failed", "out of memory"); }
	strbuf jb;
	sb_init(&jb, jhead, jcap);
	sb_puts(&jb, "{\"description\":");
	char desc[200];
	snprintf(desc, sizeof desc, "Peter-Pon %s report (%s)", strcmp(in->kind, "bug") ? "suggestion" : "bug",
		 m.rev[0] ? m.rev : "revision unknown");
	omng_json_str(&jb, desc);
	sb_puts(&jb, ",\"public\":false,\"files\":{");      /* ⛔ a SECRET gist: never listed, reachable by its link only */
	gist_member(&jb, true, GH_F_README, rb.buf, rb.len);
	gist_member(&jb, false, GH_F_DETAILS, db.buf, db.len);
	if (nidx > 0) gist_member(&jb, false, GH_F_INDEX, g_index, (u32)nidx);
	if (in->extra_name[0]) gist_member(&jb, false, in->extra_name, in->extra, (u32)strlen(in->extra));
	if (jb.overflow || rb.overflow || db.overflow) {
		free(jhead);
		if (rfd >= 0) close(rfd);
		return refuse(GH_FAILED, "failed", "the gist did not fit in its buffer");
	}
	/* the pieces: the head, then per part "," "NAME":{"content":"  <base64 of the file's slice>  "} , then "}}" */
	static struct gh_piece pcs[64];
	static char partnames[16][80];
	u32 np = 0;
	pcs[np++] = (struct gh_piece){ jb.buf, jb.len, -1, 0, 0 };
	for (u32 i = 0; rep.have && i < rep.parts && i < ARRAY_LEN(partnames) && np + 3 < ARRAY_LEN(pcs); i++) {
		if (rep.parts == 1) snprintf(partnames[i], sizeof partnames[i], ",\"" GH_F_REPORT "\":{\"content\":\"");
		else snprintf(partnames[i], sizeof partnames[i], ",\"" GH_F_REPORT ".%03u\":{\"content\":\"", i);
		pcs[np++] = (struct gh_piece){ partnames[i], (u32)strlen(partnames[i]), -1, 0, 0 };
		s64 off = (s64)i * GH_PART_RAW;
		u32 len = (u32)MIN((s64)GH_PART_RAW, (s64)rep.bytes - off);
		pcs[np++] = (struct gh_piece){ NULL, 0, rfd, off, len };
		pcs[np++] = (struct gh_piece){ "\"}", 2, -1, 0, 0 };
	}
	pcs[np++] = (struct gh_piece){ "}}", 2, -1, 0, 0 };
	struct gh_body gb = { pcs, np };

	static char title[256], body[16 * 1024];
	strbuf tb, bb;
	sb_init(&tb, title, sizeof title);
	gh_issue_title(&tb, in, &m);

	if (dry) {
		sb_init(&bb, body, sizeof body);
		gh_issue_body(&bb, in, &m, gist ? "https://gist.github.com/(the gist made with it)" : NULL);
		u64 gbytes = 0;
		for (u32 i = 0; i < np; i++) gbytes += pcs[i].p ? pcs[i].n : gh_b64_len(pcs[i].len);
		head(true, "dry-run");
		put_str("repo", c.repo);
		put_str("title", title);
		put_str("body", body);
		sb_printf(&g_o, ",\"labels\":[\"%s\"],\"gist\":", strcmp(in->kind, "bug") ? "enhancement" : "bug");
		if (gist) {
			sb_printf(&g_o, "{\"public\":false,\"bytes\":%llu,\"files\":[\"" GH_F_README "\",\"" GH_F_DETAILS "\"",
				  (unsigned long long)gbytes);
			if (nidx > 0) sb_puts(&g_o, ",\"" GH_F_INDEX "\"");
			if (in->extra_name[0]) { sb_putc(&g_o, ','); omng_json_str(&g_o, in->extra_name); }
			for (u32 i = 0; rep.have && i < rep.parts; i++) {
				if (rep.parts == 1) sb_puts(&g_o, ",\"" GH_F_REPORT "\"");
				else sb_printf(&g_o, ",\"" GH_F_REPORT ".%03u\"", i);
			}
			sb_puts(&g_o, "],\"readme\":");
			omng_json_strn(&g_o, rb.buf, rb.len);
			sb_puts(&g_o, ",\"details\":");
			omng_json_strn(&g_o, db.buf, db.len);
			sb_putc(&g_o, '}');
		} else sb_puts(&g_o, "null");
		put_report(&rep, rpath);
		sb_puts(&g_o, ",\"fallback\":{");
		if (!put_fallback(in, &m, &rep)) sb_puts(&g_o, "\"new_issue_url\":null");
		sb_putc(&g_o, '}');
		free(jhead);
		if (rfd >= 0) close(rfd);
		return done(GH_OK);
	}

	struct gh_resp r;
	char gist_url[160] = "", gist_id[64] = "";
	if (gist) {
		resp_init(&r);
		int hr = gh_https("POST", GH_API, "/gists", t.token, false, &gb, &r, 120000);
		free(jhead);
		if (rfd >= 0) close(rfd);
		if (hr) { explicit_bzero(&t, sizeof t); return unreachable(&r); }
		if (r.status == 401) {
			explicit_bzero(&t, sizeof t);
			tok_forget();
			return refuse(GH_NO_LOGIN, "login-expired", "GitHub no longer accepts the module's login (revoked or expired): log in again");
		}
		if (r.status != 201 || !first_str(r.body, "id", gist_id, sizeof gist_id) ||
		    !first_str(r.body, "html_url", gist_url, sizeof gist_url) || strncmp(gist_url, "https://gist.github.com/", 24)) {
			char msg[200];
			gh_message(&r, msg, sizeof msg);
			explicit_bzero(&t, sizeof t);
			return refuse(GH_FAILED, "gist-refused", "GitHub refused the gist (HTTP %d%s%s)", r.status, msg[0] ? ": " : "", msg);
		}
		for (const char *q = gist_id; *q; q++)
			if (!((*q >= 'a' && *q <= 'f') || (*q >= '0' && *q <= '9'))) { gist_id[0] = 0; break; }
	} else {
		free(jhead);
		if (rfd >= 0) close(rfd);
	}

	sb_init(&bb, body, sizeof body);
	gh_issue_body(&bb, in, &m, gist ? gist_url : NULL);
	static char ij[40 * 1024];
	strbuf ib;
	sb_init(&ib, ij, sizeof ij);
	sb_puts(&ib, "{\"title\":");
	omng_json_str(&ib, title);
	sb_puts(&ib, ",\"body\":");
	omng_json_strn(&ib, bb.buf, bb.len);
	sb_printf(&ib, ",\"labels\":[\"%s\"]}", strcmp(in->kind, "bug") ? "enhancement" : "bug");
	char ipath[200];
	snprintf(ipath, sizeof ipath, "/repos/%s/issues", c.repo);
	struct gh_piece ipc = { ib.buf, ib.len, -1, 0, 0 };
	struct gh_body igb = { &ipc, 1 };
	resp_init(&r);
	int hr = (ib.overflow || bb.overflow) ? -2 : gh_https("POST", GH_API, ipath, t.token, false, &igb, &r, 60000);
	char issue_url[200] = "";
	s64 number = 0;
	bool ok = hr == 0 && r.status == 201 && first_str(r.body, "html_url", issue_url, sizeof issue_url) &&
		  !strncmp(issue_url, "https://github.com/", 19);
	if (ok) {
		struct jv d = jv_at(r.body, r.body + r.len);
		number = d.n ? jv_get_s64(d, "number", 0) : 0;
	}
	if (!ok) {
		/* no orphan: the gist goes again (best effort) — nothing posted half */
		int st = r.status;
		struct gh_resp r0 = r;
		char msg[200];
		gh_message(&r0, msg, sizeof msg);
		bool gone = false;
		if (gist && gist_id[0]) {
			char gp[96];
			snprintf(gp, sizeof gp, "/gists/%s", gist_id);
			struct gh_resp rd;
			resp_init(&rd);
			gone = !gh_https("DELETE", GH_API, gp, t.token, false, NULL, &rd, 30000) && rd.status == 204;
		}
		explicit_bzero(&t, sizeof t);
		if (st == 401) tok_forget();
		if (hr == -2) return refuse(GH_FAILED, "failed", "the issue did not fit in its buffer");
		if (hr) return unreachable(&r0);
		if (st == 401) return refuse(GH_NO_LOGIN, "login-expired", "GitHub no longer accepts the module's login: log in again");
		return refuse(GH_FAILED, "issue-refused", "GitHub refused the issue (HTTP %d%s%s)%s", st, msg[0] ? ": " : "", msg,
			      !gist ? "" : gone ? "; the gist was deleted again" : "; the gist could not be deleted: it stays secret, remove it on GitHub");
	}
	explicit_bzero(&t, sizeof t);
	last_write(whash, issue_url, number, gist ? gist_url : NULL);
	head(true, "posted");
	sb_puts(&g_o, ",\"issue\":{\"url\":");
	omng_json_str(&g_o, issue_url);
	sb_printf(&g_o, ",\"number\":%lld}", (long long)number);
	sb_puts(&g_o, ",\"gist\":");
	if (gist) {
		sb_puts(&g_o, "{\"url\":");
		omng_json_str(&g_o, gist_url);
		sb_puts(&g_o, ",\"public\":false}");
	} else sb_puts(&g_o, "null");
	put_report(&rep, rpath);
	return done(GH_OK);
}

static int cmd_fallback(const char *self, const char *src, bool detach, int job_fd)
{
	const char *bad = input_read(src);
	if (job_fd >= 0) unlink(gh_p(OMNG_GH_JOB_IN));
	if (bad) return refuse(GH_USAGE, "bad-input", "%s", bad);
	struct gh_input *in = &g_input;
	struct cfg c;
	cfg_read(&c);
	if (!c.repo[0]) return refuse(GH_FAILED, "not-configured", "this firmware was built without its repository's address");
	if (!job_begin("fallback", job_fd)) return refuse(GH_FAILED, "busy", "another report is being sent: wait for it to finish");
	if (detach) return job_detach(self, "fallback", g_in, g_in_n);
	struct gh_module m;
	module_read(&m, &c);
	struct jv dj = jv_at(g_in, g_in + strlen(g_in));
	s64 w = dj.n ? jv_get_s64(dj, "wait_s", 12) : 12;
	struct gh_report rep;
	char rpath[512] = "";
	int rfd = -1;
	memset(&rep, 0, sizeof rep);
	if (in->report) report_get(in, (u32)(w < 0 ? 0 : w > 60 ? 60 : w), &rep, rpath, sizeof rpath, &rfd, g_index, sizeof g_index);
	else snprintf(rep.note, sizeof rep.note, "left out by the owner");
	if (rfd >= 0) close(rfd);
	static char det[1024];
	strbuf db;
	sb_init(&db, det, sizeof det);
	gh_details_text(&db, in);
	head(true, "fallback");
	sb_putc(&g_o, ',');
	if (!put_fallback(in, &m, &rep)) return refuse(GH_FAILED, "failed", "the new-issue link could not be built");
	put_report(&rep, rpath);
	put_str("details_text", det);
	put_str("gist_new_url", "https://gist.github.com/");
	return done(GH_OK);
}

/* ------------------------------------------------------------------------------------------- the command line */
static const char USAGE[] =
	"usage: gh_issue status | reachable [--timeout S] | login start | login poll | logout | consent\n"
	"       gh_issue submit --input FILE|- [--dry-run | --detach] | fallback --input FILE|- [--detach]\n"
	"The GitHub issue backend of the module (LuCI's report form and omng agent issue): a public issue on the project's\n"
	"repository linking a secret gist with the logger's report (no personal data) and the line details. Login: GitHub's device\n"
	"flow (login start, then login poll at its interval). One send at a time: --detach answers at once and runs it in the\n"
	"background; status reports the send (job). Every answer is one JSON object on stdout.\n"
	"Exit: 0 done, 2 usage or a bad input, 3 consent missing, 4 not logged in, 5 GitHub not reachable, 6 refused or failed.\n";

static int usage_err(const char *fmt, const char *arg)
{
	char m[200];
	snprintf(m, sizeof m, fmt, arg ? arg : "");
	return refuse(GH_USAGE, "usage", "%s (gh_issue --help)", m);
}

int main(int argc, char **argv)
{
	signal(SIGPIPE, SIG_IGN);
	umask(077);
	if (argc < 2) return usage_err("a command is needed%s", NULL);
	if (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h") || !strcmp(argv[1], "help")) {
		io_write_str(1, USAGE);
		return GH_OK;
	}
	const char *verb = argv[1], *sub = NULL, *input = NULL;
	bool dry = false, detach = false;
	int job_fd = -1;
	u32 timeout = 10;
	int i = 2;
	if ((!strcmp(verb, "login")) && argc > 2 && argv[2][0] != '-') sub = argv[i++];
	for (; i < argc; i++) {
		if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { io_write_str(1, USAGE); return GH_OK; }
		if (!strcmp(argv[i], "--input") && i + 1 < argc) input = argv[++i];
		else if (!strcmp(argv[i], "--dry-run")) dry = true;
		else if (!strcmp(argv[i], "--detach")) detach = true;
		else if (!strcmp(argv[i], "--job-fd") && i + 1 < argc) {            /* internal: a --detach parent's child */
			char *e;
			long v = strtol(argv[++i], &e, 10);
			if (*e || v < 3 || v > 1023) return usage_err("--job-fd takes a descriptor, not %s", argv[i]);
			job_fd = (int)v;
		}
		else if (!strcmp(argv[i], "--timeout") && i + 1 < argc) {
			char *e;
			unsigned long v = strtoul(argv[++i], &e, 10);
			if (*e || v < 1 || v > 60) return usage_err("--timeout takes 1-60 seconds, not %s", argv[i]);
			timeout = (u32)v;
		} else return usage_err("unknown argument %s", argv[i]);
	}
	if (!strcmp(verb, "status")) return cmd_status();
	if (!strcmp(verb, "consent")) return cmd_consent();
	if (!strcmp(verb, "reachable")) { wd_arm(timeout + 20); return cmd_reachable(timeout); }
	if (!strcmp(verb, "logout")) return cmd_logout();
	if (!strcmp(verb, "login")) {
		wd_arm(60);
		if (sub && !strcmp(sub, "start")) return cmd_login_start();
		if (sub && !strcmp(sub, "poll")) return cmd_login_poll();
		return usage_err("login takes start or poll%s", NULL);
	}
	if (!strcmp(verb, "submit") || !strcmp(verb, "fallback")) {
		if (!input) return usage_err("%s needs --input FILE (or - for standard input)", verb);
		if (dry && (detach || job_fd >= 0)) return usage_err("--dry-run posts nothing: it takes no --detach%s", NULL);
		if (detach && !strcmp(input, "-")) return usage_err("--detach needs --input FILE%s", NULL);
		const char *self = argv[0][0] == '/' ? argv[0] : OMNG_BIN_GH_ISSUE;
		if (!strcmp(verb, "fallback")) { wd_arm(120); return cmd_fallback(self, input, detach, job_fd); }
		wd_arm(dry ? 120 : 420);
		return cmd_submit(self, input, dry, detach, job_fd);
	}
	return usage_err("unknown command %s", verb);
}
