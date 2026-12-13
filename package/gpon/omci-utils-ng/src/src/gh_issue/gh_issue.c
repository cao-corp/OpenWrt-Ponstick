/* SPDX-License-Identifier: GPL-2.0-only */
/*@ gh_issue.c — the GitHub issue backend (TASKS #764, W1274; design port_scoping/a4_specs/W1274_github_issue_backend.md).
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
static char g_out[256 * 1024];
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

/*@ ------------------------------------------------------------------------------------------- THE JOB (TASKS #777 R2) */
/*@ one send at a time for the whole module (LuCI and the agent alike): the lock is held for the whole send, by this process or —
 * --detach — by the child that inherited it; the state file says what runs and, at the end, its answer */
static int g_job_fd = -1;
static bool g_job_active;
static char g_job_action[16];
static u64 g_job_started;

static void job_state_write(const char *answer, u32 n)
{
	static char b[300 * 1024];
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
	static char b[300 * 1024];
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

static int cmd_consent(const char *kind)
{
	const char *t = gh_consent_text(kind);
	if (!t) return refuse(GH_USAGE, "usage", "consent --kind takes bug, suggestion, model_works or model_data, not %s", kind);
	head(true, "consent");
	put_str("kind", kind && kind[0] ? kind : "bug");
	put_str("text", t);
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
			p.interval = (iv > p.interval && iv <= 300) ? iv : p.interval + 5;   /*@ RFC 8628 §3.5: +5 s unless told */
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
	/*@ the board as `omng stick_id` identifies it (W1135: the one DTB names every stick "Huawei MA5671A"), else the DTB's model */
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

/* ⛔ THE report rule: only a pack the logger made WITHOUT the owner's consent to personal data goes to GitHub — judged
 * by the ARCHIVE'S OWN BYTES (omng_report.h, report_get). The running logger's flag below is NOT that judge: it only spares a
 * logger recording with consent a pack the judge would refuse (and says at once what to do) */ /*@ D12/D38 */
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


/*@ ------------------------------------------------------------------------------------------- W1446 part RP: the helpers */
/* a child's environment: the minimal one (NULL) on the unit; in the tests' sandbox ($OMNG_GH_ROOT) the root handed on to the
 * programs that read the unit's files (omng profile: OMNG_PROFILE_ROOT) and qemu's own variables (a child under binfmt) */
static const char *const *child_env(void)
{
	static char root[600], ld[600], cpu[64];
	static const char *env[6];
	if (!gh_root()[0]) return NULL;
	u32 k = 0;
	snprintf(root, sizeof root, "OMNG_PROFILE_ROOT=%s", gh_root());
	env[k++] = root;
	env[k++] = "PATH=/usr/sbin:/usr/bin:/sbin:/bin";
	if (getenv("QEMU_LD_PREFIX")) { snprintf(ld, sizeof ld, "QEMU_LD_PREFIX=%s", getenv("QEMU_LD_PREFIX")); env[k++] = ld; }
	if (getenv("QEMU_CPU")) { snprintf(cpu, sizeof cpu, "QEMU_CPU=%s", getenv("QEMU_CPU")); env[k++] = cpu; }
	env[k] = NULL;
	return env;
}

static void hex_digest(const void *p, size_t n, char out[65])
{
	struct sha256 h;
	u8 d[SHA256_LEN];
	sha256_init(&h);
	sha256_update(&h, p, n);
	sha256_final(&h, d);
	for (u32 i = 0; i < SHA256_LEN; i++) snprintf(out + 2 * i, 3, "%02x", d[i]);
}

/* THE OWN-VALUES SEARCH (R695 I5: "the search the profile Share already does"): `omng profile scan FILE --json`, THE Share's
 * check — this unit's GPON serial, PLOAM password, LOID pair, MACs and addresses, each in every spelling the scan knows, and
 * what is shaped like another unit's serial or MAC (src/profile/pf_scan.c) — over the file. 0 = none found · 1 = one found (what = the KIND of value, never the value) · -1 = the search could not run (why):
 * the caller refuses either way (fail closed — never "nothing to search for") */
static int own_scan(const char *path, char *what, u32 cap)
{
	static char out[16 * 1024];
	char prog[512];
	snprintf(prog, sizeof prog, "%s", gh_p(OMNG_PROGRAM_PATH));
	const char *av[] = { prog, "profile", "scan", path, "--json", NULL };
	int status = 0;
	bool trunc = false;
	what[0] = 0;
	long n = proc_capture_ex(av, child_env(), PROC_NULL, out, sizeof out, 60000, &status, &trunc);
	if (n < 0 || !WIFEXITED(status)) { snprintf(what, cap, "the search for this unit's own values could not run"); return -1; }
	int rc = WEXITSTATUS(status);
	if (rc == 0) return 0;
	struct jv d = n > 0 && !trunc ? jv_at(out, out + n) : (struct jv){ NULL, 0 };
	if (rc == 4 && d.n && jv_get_str(d, "refused.why", what, cap) && what[0]) return 1;
	snprintf(what, cap, "the search for this unit's own values failed (exit %d)", rc);
	return -1;
}

/* the scrubbed session's own header says it was exported WITHOUT personal data: the INDEX.txt line (omng_report.h) among its
 * first lines, the value exactly MASKED */
static bool session_masked(const char *t, size_t n)
{
	static const char want[] = OMNG_REPORT_PD_KEY "\"" OMNG_REPORT_PD_MASKED "\"";
	size_t kl = sizeof OMNG_REPORT_PD_KEY - 1;
	const char *p = t, *e = t + n;
	for (u32 line = 0; p < e && line < 12; line++) {
		const char *nl = memchr(p, '\n', (size_t)(e - p));
		size_t ll = nl ? (size_t)(nl - p) : (size_t)(e - p);
		if (ll >= kl && !memcmp(p, OMNG_REPORT_PD_KEY, kl))
			return ll == sizeof want - 1 && !memcmp(p, want, ll);     /* the FIRST such line decides */
		if (!nl) break;
		p = nl + 1;
	}
	return false;
}

/*@ ------------------------------------------------------------------------------------------- W1446 part RP: THE FOREIGN SESSION
 * (R695 I5) — the original ONT's OMCI frames, extracted from its log by the page (part LU) and handed over in chunks:
 *   gh_issue foreign put  --input FILE|-   {id, seq, frames:["<hex 44-48 B>", …], dir?:"olt"|"ont"|null}
 *   gh_issue foreign done --input FILE|-   {id}
 *   gh_issue foreign clear
 * BOUNDS (the unit has 64 MB of RAM and /tmp is RAM; the logger's own tree is capped at 4 MB and omcid's recording is 128 KiB):
 * at most GH_FOREIGN_FRAMES_MAX (4,096) frames a session, GH_FOREIGN_CHUNK_MAX (256) a call — the staged frames 4,096 x 50 B =
 * 200 KiB, the format-3 log 4,096 x 68 B + 64 = 278 KiB, the exported text at most GH_FILE_TEXT_MAX (900,000 B): under 1.4 MB of
 * /tmp at most, and ONE session at a time (seq 0 starts a new one and removes the earlier; another id's chunk is refused).
 * done writes the frames as a format-3 OMCI log (src/common/omci_log.h, omcid's own writer), runs THE LOGGER's no-consent export
 * of it — `pon_watch --scrub-omci LOG` (omci_trace --mask, then the logger's own line filter and personal-data pass: the export a
 * PON Logger report made without personal data gets; ONE scrubber, no copy of it here) — keeps the text only when its own header
 * says "masked", then searches it for this unit's own values: a hit removes it and refuses, naming the kind of value. */
#include "../common/omci_log.h"
#define FOREIGN_REC 50u                                   /* a staged frame: dir, len, the bytes (48) */
static const char *fpath(const char *name)
{
	static char ring[4][600];
	static u32 k;
	char *o = ring[k++ & 3u];
	snprintf(o, 600, "%s/%s", gh_p(OMNG_GH_FOREIGN), name);
	return o;
}

static bool foreign_dir(void)
{
	struct stat st;
	if (mkdir(gh_p(OMNG_GH_FOREIGN), 0700) && errno != EEXIST) return false;
	return !lstat(gh_p(OMNG_GH_FOREIGN), &st) && S_ISDIR(st.st_mode) && st.st_uid == geteuid() && !(st.st_mode & 077);
}

static void foreign_wipe(void)
{
	static const char *const names[] = { "id", "frames", "session.omci", "session.txt", "session.txt.tmp" };
	for (u32 i = 0; i < ARRAY_LEN(names); i++) unlink(fpath(names[i]));
}

static bool id_ok(const char *id)
{
	u32 n = 0;
	for (; id[n]; n++)
		if (!((id[n] >= 'a' && id[n] <= 'z') || (id[n] >= 'A' && id[n] <= 'Z') || (id[n] >= '0' && id[n] <= '9') || id[n] == '-' ||
		      id[n] == '_'))
			return false;
	return n >= 1 && n <= 32;
}

static int cmd_foreign_put(const char *src)
{
	static char in[GH_FOREIGN_CHUNK_MAX * 100u + 4096u];
	long n = !strcmp(src, "-") ? io_read_full(0, in, sizeof in - 1) : io_read_file(src, in, sizeof in);
	if (n <= 0 || n >= (long)sizeof in - 1) return refuse(GH_USAGE, "bad-input", "the chunk cannot be read, or is larger than %u frames take",
							     GH_FOREIGN_CHUNK_MAX);
	in[n] = 0;
	struct jv d, fr, x;
	char id[40] = "", dir[8] = "";
	s64 seq = -1;
	if (!jv_strict(in, (u32)n, 4, true, &d) || !jv_is(d, '{')) return refuse(GH_USAGE, "bad-input", "the chunk is not one JSON object");
	if (!jv_get_str(d, "id", id, sizeof id) || !id_ok(id)) return refuse(GH_USAGE, "bad-input", "id must be 1-32 of [A-Za-z0-9_-]");
	if (!jv_get(d, "seq", &x) || !jv_s64(x, &seq) || seq < 0 || seq > 100000) return refuse(GH_USAGE, "bad-input", "seq must be 0, 1, 2, ...");
	if (jv_get(d, "dir", &x) && !jv_is_null(x) && (!jv_str(x, dir, sizeof dir) || (strcmp(dir, "olt") && strcmp(dir, "ont"))))
		return refuse(GH_USAGE, "bad-input", "dir must be olt, ont or null");
	if (!jv_get(d, "frames", &fr) || !jv_is(fr, '[')) return refuse(GH_USAGE, "bad-input", "frames must be a list of hex messages");
	static u8 rec[GH_FOREIGN_CHUNK_MAX][FOREIGN_REC];
	u32 nf = 0;
	struct jit it;
	struct jv e;
	(void)jit_start(fr, &it);
	while (jit_next(&it, NULL, &e)) {
		char hex[128];
		u8 m[48];
		u32 len = 0;
		if (nf >= GH_FOREIGN_CHUNK_MAX) return refuse(GH_USAGE, "bad-input", "a chunk carries at most %u frames", GH_FOREIGN_CHUNK_MAX);
		if (!jv_str(e, hex, sizeof hex) || !gh_frame_parse(hex, m, &len))
			return refuse(GH_USAGE, "bad-input", "frame %u of chunk %lld is not one OMCI baseline message (44-48 bytes as hex)", nf,
				      (long long)seq);
		memset(rec[nf], 0, FOREIGN_REC);
		rec[nf][0] = (u8)(!dir[0] ? gh_frame_dir(m) : !strcmp(dir, "olt") ? 0u : 1u);
		rec[nf][1] = (u8)len;
		memcpy(rec[nf] + 2, m, len);
		nf++;
	}
	if (!foreign_dir()) return refuse(GH_FAILED, "failed", "the foreign session's directory cannot be made");
	char have[40] = "";
	long hn = io_read_file(fpath("id"), have, sizeof have);
	if (hn > 0) have[strcspn(have, "\n")] = 0;
	struct stat st;
	s64 held = !stat(fpath("frames"), &st) ? (s64)(st.st_size / FOREIGN_REC) : 0, want_seq = 0;
	if (seq == 0) {
		foreign_wipe();                                   /* a second session replaces the first */
		held = 0;
		if (io_replace_file(fpath("id"), id, strlen(id), 0600)) return refuse(GH_FAILED, "failed", "the session cannot be started");
	} else {
		char nx[24] = "";
		if (hn <= 0 || strcmp(have, id)) return refuse(GH_FAILED, "unknown-session", "no session %s is being received (start it with seq 0)", id);
		if (io_read_file(fpath("next"), nx, sizeof nx) > 0) want_seq = strtoll(nx, NULL, 10);
		if (seq != want_seq) return refuse(GH_FAILED, "out-of-order", "chunk %lld came where chunk %lld was due", (long long)seq,
						   (long long)want_seq);
	}
	if ((u64)held + nf > GH_FOREIGN_FRAMES_MAX) {
		foreign_wipe();
		unlink(fpath("next"));
		return refuse(GH_FAILED, "too-large", "a session holds at most %u messages: this one is longer (send the part around the "
			      "provisioning)", GH_FOREIGN_FRAMES_MAX);
	}
	int fd = open(fpath("frames"), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
	if (fd < 0 || io_write_all(fd, rec, (size_t)nf * FOREIGN_REC) != (long)((size_t)nf * FOREIGN_REC)) {
		if (fd >= 0) close(fd);
		return refuse(GH_FAILED, "failed", "the frames cannot be stored");
	}
	close(fd);
	char nx[24];
	int nl = snprintf(nx, sizeof nx, "%lld\n", (long long)seq + 1);
	if (io_replace_file(fpath("next"), nx, (size_t)nl, 0600)) return refuse(GH_FAILED, "failed", "the session's state cannot be stored");
	head(true, "foreign-put");
	put_str("id", id);
	sb_printf(&g_o, ",\"seq\":%lld,\"frames\":%lld,\"max\":%u", (long long)seq, (long long)(held + nf), GH_FOREIGN_FRAMES_MAX);
	return done(GH_OK);
}

static int cmd_foreign_done(const char *src)
{
	char in[256], id[40] = "", have[40] = "";
	long n = !strcmp(src, "-") ? io_read_full(0, in, sizeof in - 1) : io_read_file(src, in, sizeof in);
	if (n <= 0 || n >= (long)sizeof in - 1) return refuse(GH_USAGE, "bad-input", "the input cannot be read");
	in[n] = 0;
	struct jv d;
	if (!jv_strict(in, (u32)n, 2, true, &d) || !jv_is(d, '{') || !jv_get_str(d, "id", id, sizeof id) || !id_ok(id))
		return refuse(GH_USAGE, "bad-input", "the input must be {\"id\":…}");
	long hn = io_read_file(fpath("id"), have, sizeof have);
	if (hn > 0) have[strcspn(have, "\n")] = 0;
	if (hn <= 0 || strcmp(have, id)) return refuse(GH_FAILED, "unknown-session", "no session %s was received", id);
	/* the frames as a format-3 OMCI log (omcid's own writer: omci_trace and the logger read it as they read omcid's) */
	struct stat st;
	if (stat(fpath("frames"), &st) || st.st_size <= 0 || st.st_size % FOREIGN_REC)
		return refuse(GH_FAILED, "empty", "the session holds no message");
	u32 nf = (u32)(st.st_size / FOREIGN_REC);
	u32 bytes = OLOG_HDR_BYTES + nf * olog_align4(OLOG_REC_HDR + 48u) + OLOG_DATA_MIN;
	bytes = (bytes + 3u) & ~3u;
	u8 *recs = malloc((size_t)st.st_size), *map = aligned_alloc(8, bytes);
	if (!recs || !map) { free(recs); free(map); return refuse(GH_FAILED, "failed", "out of memory"); }
	int fd = open(fpath("frames"), O_RDONLY | O_CLOEXEC);
	long got = fd >= 0 ? io_read_full(fd, recs, (size_t)st.st_size) : -1;
	if (fd >= 0) close(fd);
	if (got != (long)st.st_size) { free(recs); free(map); return refuse(GH_FAILED, "failed", "the frames cannot be read"); }
	olog_init(map, bytes, 0, 1);
	for (u32 i = 0; i < nf; i++) {
		const u8 *r = recs + (size_t)i * FOREIGN_REC;
		olog_put(map, r[0], 0, r[0] ? 1u /* the ONT */ : 3u /* the OLT */, i, 0, r + 2, r[1], NULL, 0);
	}
	free(recs);
	int w = io_replace_file(fpath("session.omci"), map, bytes, 0600);
	free(map);
	if (w) return refuse(GH_FAILED, "failed", "the session's log cannot be written");
	/* THE LOGGER's no-consent export of it (the one scrubber) */
	char *out = malloc(GH_SESSION_TEXT_MAX + 2u);
	if (!out) return refuse(GH_FAILED, "failed", "out of memory");
	char prog[512];
	snprintf(prog, sizeof prog, "%s", gh_p(OMNG_BIN_PON_WATCH));
	const char *av[] = { prog, "--scrub-omci", fpath("session.omci"), NULL };
	int status = 0;
	bool trunc = false;
	long tn = proc_capture_ex(av, child_env(), PROC_NULL, out, GH_SESSION_TEXT_MAX + 2u, 120000, &status, &trunc);
	unlink(fpath("session.omci"));
	if (tn < 0 || !WIFEXITED(status) || WEXITSTATUS(status)) {
		free(out);
		return refuse(GH_FAILED, "scrub-failed", "the logger's export of the session failed (%s)", tn < 0 ? strerror((int)-tn) : "its exit code");
	}
	if (trunc || (u64)tn > GH_SESSION_TEXT_MAX) {
		free(out);
		return refuse(GH_FAILED, "too-large", "the exported session is longer than the module can search for its own values (%u "
			      "bytes): send fewer messages (the part around the provisioning)", GH_SESSION_TEXT_MAX);
	}
	if (!session_masked(out, (size_t)tn)) {               /* ⛔ judged by its own text: only "masked" leaves */
		free(out);
		return refuse(GH_FAILED, "scrub-failed", "the logger's export does not say it was made without personal data: nothing is kept");
	}
	if (io_replace_file(fpath("session.txt"), out, (size_t)tn, 0600)) { free(out); return refuse(GH_FAILED, "failed", "the session cannot be written"); }
	char dg[65];
	hex_digest(out, (size_t)tn, dg);
	free(out);
	char what[240];
	int sr = own_scan(fpath("session.txt"), what, sizeof what);
	if (sr) {
		unlink(fpath("session.txt"));                     /* ⛔ a hit: nothing of it stays to be sent */
		return refuse(GH_FAILED, sr > 0 ? "own-value" : "scan-failed", sr > 0 ? "the session holds %s of THIS module: it is not sent"
			      : "%s: nothing is sent", what);
	}
	head(true, "foreign-done");
	put_str("id", id);
	sb_printf(&g_o, ",\"frames\":%u,\"bytes\":%ld,\"sha256\":\"%s\",\"path\":", nf, tn, dg);
	omng_json_str(&g_o, fpath("session.txt") + strlen(gh_root()));
	put_str("personal_data", OMNG_REPORT_PD_MASKED);
	return done(GH_OK);
}

static int cmd_foreign_clear(void)
{
	foreign_wipe();
	unlink(fpath("next"));
	head(true, "foreign-cleared");
	return done(GH_OK);
}

/*@ ------------------------------------------------------------------------------------------- W1446 part RP: THE SEALED BLOCK (I6) */
static int cmd_seal(const char *in_path, const char *out_path, const char *key_path)
{
	if (!in_path || !out_path) return refuse(GH_USAGE, "usage", "seal needs --in FILE and --out FILE (gh_issue --help)");
	char why[240];
	static char key[2048];
	if (key_path) {
		long kn = io_read_file(key_path, key, sizeof key);
		if (kn <= 0) return refuse(GH_USAGE, "bad-input", "the key %s cannot be read", key_path);
	}
	int fd = open(in_path, O_RDONLY | O_CLOEXEC);
	struct stat st;
	if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode)) { if (fd >= 0) close(fd); return refuse(GH_USAGE, "bad-input", "%s cannot be read", in_path); }
	if ((u64)st.st_size > GH_SEAL_IN_MAX) {
		close(fd);
		return refuse(GH_FAILED, "too-large", "%s is larger than a sealed block takes (%u bytes)", in_path, GH_SEAL_IN_MAX);
	}
	u8 *buf = malloc((size_t)st.st_size + 1u);
	long n = buf ? io_read_full(fd, buf, (size_t)st.st_size) : -ENOMEM;
	close(fd);
	if (n != (long)st.st_size) { free(buf); return refuse(GH_FAILED, "failed", "%s cannot be read whole", in_path); }
	char *text = NULL;
	u32 tl = 0;
	int r = gh_seal(buf, (u32)n, key_path ? key : NULL, &text, &tl, why, sizeof why);
	explicit_bzero(buf, (size_t)n);
	free(buf);
	if (r) return refuse(r == -EFBIG ? GH_FAILED : r == -EINVAL ? GH_USAGE : GH_FAILED, r == -EFBIG ? "too-large" : "failed", "%s", why);
	int wr = io_replace_file(out_path, text, tl, 0600);
	free(text);
	if (wr) return refuse(GH_FAILED, "failed", "%s cannot be written (%s)", out_path, strerror(-wr));
	head(true, "sealed");
	sb_printf(&g_o, ",\"bytes_in\":%ld,\"bytes_out\":%u,\"max_out\":%u,\"recipient\":", n, tl, GH_SEAL_TEXT_MAX);
	omng_json_str(&g_o, key_path ? "the key given (--key)" : "the project's key");
	put_str("path", out_path);
	return done(GH_OK);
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
	if (gh_model_kind(in)) {                               /*@ W1446 RP: what a model report carries, not its (optional) words */
		const char *v[] = { in->device, in->original, in->model_report, in->session, in->sealed };
		for (u32 i = 0; i < ARRAY_LEN(v); i++) { sha256_update(&h, "\n", 1); sha256_update(&h, v[i], strlen(v[i])); }
		const char *f[] = { in->session, in->sealed };
		for (u32 i = 0; i < ARRAY_LEN(f); i++) {
			struct stat st;
			char m[64];
			int ml = f[i][0] && !stat(f[i], &st) ? snprintf(m, sizeof m, "\n%lld.%lld", (long long)st.st_size, (long long)st.st_mtime) : 0;
			if (ml > 0) sha256_update(&h, m, (size_t)ml);
		}
	}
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

/* a gist's head — {"description":…,"public":false,"files":{ — for the report's gist and the model data's alike */
static void gist_head(strbuf *sb, const char *desc)
{
	sb_puts(sb, "{\"description\":");
	omng_json_str(sb, desc);
	sb_puts(sb, ",\"public\":false,\"files\":{");      /* ⛔ a SECRET gist: never listed, reachable by its link only */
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


/*@ ------------------------------------------------------------------------------------------- W1446 part RP: the model reports (I4) */
/* model_works' document: the input's (until part RU's command lands, the page hands it in: said by source "input"), else
 * `omng agent model_report --json` (source "omng"); NULL and why when neither gives one */
static const char *model_doc(struct gh_input *in, const char **source, char *why, u32 cap)
{
	if (in->model_report_n) { *source = "input"; return in->model_report; }
	char prog[512];
	snprintf(prog, sizeof prog, "%s", gh_p(OMNG_PROGRAM_PATH));
	const char *av[] = { prog, "agent", "model_report", "--json", NULL };
	int status = 0;
	bool trunc = false;
	long n = proc_capture_ex(av, child_env(), PROC_NULL, in->model_report, sizeof in->model_report, 30000, &status, &trunc);
	struct jv d;
	if (n <= 0 || trunc || !WIFEXITED(status) || WEXITSTATUS(status) || !jv_strict(in->model_report, (u32)n, 16, true, &d) ||
	    !jv_is(d, '{')) {
		in->model_report[0] = 0;
		snprintf(why, cap, "the module could not make its model report (omng agent model_report): give it as model_report");
		return NULL;
	}
	while (n > 0 && (in->model_report[n - 1] == '\n' || in->model_report[n - 1] == ' ')) in->model_report[--n] = 0;
	in->model_report_n = (u32)n;
	struct jv r = { in->model_report, (u32)n };
	if (!in->device[0] && !jv_get_str(r, "model.device", in->device, sizeof in->device) &&
	    !jv_get_str(r, "model.name", in->device, sizeof in->device) && !jv_get_str(r, "model", in->device, sizeof in->device))
		jv_get_str(r, "device", in->device, sizeof in->device);
	if (in->device[0] && !gh_device_ok(in->device)) in->device[0] = 0;
	if (!in->original[0]) jv_get_str(r, "original_is_model", in->original, sizeof in->original);
	*source = "omng";
	return in->model_report;
}

/* a model_data file: the foreign session (only THE file `foreign done` wrote, whose own header says "masked") or a sealed block
 * (only a sealed block's text); its bytes in *buf (malloc()ed), NULL and why when it is not one */
static char *model_file(const char *path, bool session, u32 *len, char *why, u32 cap)
{
	*len = 0;
	if (session) {
		char want[600], a[PATH_MAX], b[PATH_MAX];
		snprintf(want, sizeof want, "%s", fpath("session.txt"));
		if (!realpath(path, a) || !realpath(want, b) || strcmp(a, b)) {
			snprintf(why, cap, "session must be the foreign session the module exported (gh_issue foreign done): %s", want + strlen(gh_root()));
			return NULL;
		}
	}
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	struct stat st;
	u32 max = session ? GH_SESSION_TEXT_MAX : GH_SEAL_TEXT_MAX;
	if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || (u64)st.st_size > max) {
		if (fd >= 0) close(fd);
		snprintf(why, cap, "%s cannot be read, or is larger than it may be (%u bytes)", path, max);
		return NULL;
	}
	char *b = malloc((size_t)st.st_size + 1u);
	long n = b ? io_read_full(fd, b, (size_t)st.st_size) : -1;
	close(fd);
	if (n != (long)st.st_size) { free(b); snprintf(why, cap, "%s cannot be read whole", path); return NULL; }
	b[n] = 0;
	if (session ? !session_masked(b, (size_t)n) : !gh_sealed_ok(b, (u32)n)) {
		free(b);
		snprintf(why, cap, session ? "the session's own header does not say it was exported without personal data" :
			 "%s is not a sealed block (" GH_SEAL_MAGIC ")", path);
		return NULL;
	}
	*len = (u32)n;
	return b;
}

static int cmd_submit_model(struct gh_input *in, const struct cfg *c, const struct gh_module *m, struct tok *t, bool dry,
			    const char *whash)
{
	char why[300];
	const char *source = NULL;
	bool works = !strcmp(in->kind, "model_works");
	char *sess = NULL, *seal = NULL;
	u32 sn = 0, xn = 0;
	struct gh_part ps = { -1, "" }, px = { -1, "" };
#define MFAIL(rc, code, ...) do { free(sess); free(seal); explicit_bzero(t, sizeof *t); return refuse(rc, code, __VA_ARGS__); } while (0)
	if (works) {
		if (!model_doc(in, &source, why, sizeof why)) MFAIL(GH_FAILED, "model-report-missing", "%s", why);
		if (!in->device[0]) MFAIL(GH_USAGE, "bad-input", "the model report names no model: give device");
		/* the document leaves in the PUBLIC issue: searched for this unit's own values first */
		const char *tmp = gh_p("/var/run/omci_github.doc");
		if (io_replace_file(tmp, in->model_report, in->model_report_n, 0600)) MFAIL(GH_FAILED, "failed", "the report cannot be staged");
		int sr = own_scan(tmp, why, sizeof why);
		unlink(tmp);
		if (sr) MFAIL(GH_FAILED, sr > 0 ? "own-value" : "scan-failed", sr > 0 ? "the model report holds %s of THIS module: it is "
			      "not sent" : "%s: nothing is sent", why);
	} else {
		if (in->session[0]) {
			if (!(sess = model_file(in->session, true, &sn, why, sizeof why))) MFAIL(GH_USAGE, "bad-input", "%s", why);
			char what[240];
			int sr = own_scan(fpath("session.txt"), what, sizeof what);      /* again: the file may be older than a change */
			if (sr) MFAIL(GH_FAILED, sr > 0 ? "own-value" : "scan-failed", sr > 0 ? "the session holds %s of THIS module: it is "
				      "not sent" : "%s: nothing is sent", what);
			ps.bytes = sn;
			hex_digest(sess, sn, ps.sha256);
		}
		if (in->sealed[0]) {
			if (!(seal = model_file(in->sealed, false, &xn, why, sizeof why))) MFAIL(GH_USAGE, "bad-input", "%s", why);
			px.bytes = xn;
			hex_digest(seal, xn, px.sha256);
		}
	}
	static char title[256], body[96 * 1024], readme[8 * 1024], details[2 * 1024];
	strbuf tb, bb, rb, db;
	sb_init(&tb, title, sizeof title);
	gh_issue_title(&tb, in, m);
	sb_init(&rb, readme, sizeof readme);
	sb_init(&db, details, sizeof details);
	if (!works) { gh_md_readme(&rb, in, m, &ps, &px); gh_md_details(&db, in, m, &ps, &px); }
	/* the gist (model_data): README.md, details.json, the session, the sealed block */
	char *gj = NULL;
	strbuf gb;
	if (!works) {
		u32 gcap = 16u * 1024u + (sn + xn) * 6u;
		if (!(gj = malloc(gcap))) MFAIL(GH_FAILED, "failed", "out of memory");
		sb_init(&gb, gj, gcap);
		char desc[200];
		snprintf(desc, sizeof desc, "Peter-Pon model data: %s (%s)", in->device, m->rev[0] ? m->rev : "revision unknown");
		gist_head(&gb, desc);
		gist_member(&gb, true, GH_F_README, rb.buf, rb.len);
		gist_member(&gb, false, GH_F_DETAILS, db.buf, db.len);
		if (sess) gist_member(&gb, false, GH_F_SESSION, sess, sn);
		if (seal) gist_member(&gb, false, GH_F_SEALED, seal, xn);
		sb_puts(&gb, "}}");
		if (gb.overflow || rb.overflow || db.overflow) { free(gj); MFAIL(GH_FAILED, "failed", "the gist did not fit in its buffer"); }
	}
	if (dry) {
		sb_init(&bb, body, sizeof body);
		gh_issue_body(&bb, in, m, works ? NULL : "https://gist.github.com/(the gist made with it)");
		head(true, "dry-run");
		put_str("repo", c->repo);
		put_str("title", title);
		put_str("body", body);
		sb_puts(&g_o, ",\"labels\":[");
		gh_labels(&g_o, in);
		sb_puts(&g_o, "],\"gist\":");
		if (works) sb_puts(&g_o, "null");
		else {
			sb_printf(&g_o, "{\"public\":false,\"bytes\":%u,\"files\":[\"" GH_F_README "\",\"" GH_F_DETAILS "\"%s%s],\"readme\":", gb.len,
				  sess ? ",\"" GH_F_SESSION "\"" : "", seal ? ",\"" GH_F_SEALED "\"" : "");
			omng_json_strn(&g_o, rb.buf, rb.len);
			sb_puts(&g_o, ",\"details\":");
			omng_json_strn(&g_o, db.buf, db.len);
			/* the session's head as it would be posted (the rest: its size and digest in details) */
			sb_puts(&g_o, ",\"session_head\":");
			if (sess) omng_json_strn(&g_o, sess, MIN(sn, 2048u)); else sb_puts(&g_o, "null");
			sb_putc(&g_o, '}');
		}
		sb_puts(&g_o, ",\"report\":null");
		put_str("model_report_source", source);
		sb_puts(&g_o, ",\"fallback\":{");
		static char url[GH_URL_MAX + 512];
		strbuf ub;
		sb_init(&ub, url, sizeof url);
		bool cut = false;
		if (gh_fallback_url(&ub, in, m, &cut)) {
			sb_puts(&g_o, "\"new_issue_url\":");
			omng_json_str(&g_o, url);
			sb_printf(&g_o, ",\"url_bytes\":%u,\"body_cut\":%s", ub.len, cut ? "true" : "false");
		} else sb_puts(&g_o, "\"new_issue_url\":null");
		sb_putc(&g_o, '}');
		free(gj);
		free(sess);
		free(seal);
		return done(GH_OK);
	}
	struct gh_resp r;
	char gist_url[160] = "", gist_id[64] = "";
	if (!works) {
		struct gh_piece pc = { gb.buf, gb.len, -1, 0, 0 };
		struct gh_body b = { &pc, 1 };
		resp_init(&r);
		int hr = gh_https("POST", GH_API, "/gists", t->token, false, &b, &r, 120000);
		free(gj);
		gj = NULL;
		if (hr) { free(sess); free(seal); explicit_bzero(t, sizeof *t); return unreachable(&r); }
		if (r.status == 401) { tok_forget(); MFAIL(GH_NO_LOGIN, "login-expired", "GitHub no longer accepts the module's login (revoked or expired): log in again"); }
		if (r.status != 201 || !first_str(r.body, "id", gist_id, sizeof gist_id) ||
		    !first_str(r.body, "html_url", gist_url, sizeof gist_url) || strncmp(gist_url, "https://gist.github.com/", 24)) {
			char msg[200];
			gh_message(&r, msg, sizeof msg);
			MFAIL(GH_FAILED, "gist-refused", "GitHub refused the gist (HTTP %d%s%s)", r.status, msg[0] ? ": " : "", msg);
		}
		for (const char *q = gist_id; *q; q++)
			if (!((*q >= 'a' && *q <= 'f') || (*q >= '0' && *q <= '9'))) { gist_id[0] = 0; break; }
	}
	free(sess);
	free(seal);
	sess = seal = NULL;
	sb_init(&bb, body, sizeof body);
	gh_issue_body(&bb, in, m, works ? NULL : gist_url);
	static char ij[220 * 1024];
	strbuf ib;
	sb_init(&ib, ij, sizeof ij);
	sb_puts(&ib, "{\"title\":");
	omng_json_str(&ib, title);
	sb_puts(&ib, ",\"body\":");
	omng_json_strn(&ib, bb.buf, bb.len);
	sb_puts(&ib, ",\"labels\":[");
	gh_labels(&ib, in);
	sb_puts(&ib, "]}");
	char ipath[200];
	snprintf(ipath, sizeof ipath, "/repos/%s/issues", c->repo);
	struct gh_piece ipc = { ib.buf, ib.len, -1, 0, 0 };
	struct gh_body igb = { &ipc, 1 };
	resp_init(&r);
	int hr = (ib.overflow || bb.overflow) ? -2 : gh_https("POST", GH_API, ipath, t->token, false, &igb, &r, 60000);
	char issue_url[200] = "";
	s64 number = 0;
	bool ok = hr == 0 && r.status == 201 && first_str(r.body, "html_url", issue_url, sizeof issue_url) &&
		  !strncmp(issue_url, "https://github.com/", 19);
	if (ok) {
		struct jv d = jv_at(r.body, r.body + r.len);
		number = d.n ? jv_get_s64(d, "number", 0) : 0;
	}
	if (!ok) {
		int st = r.status;
		struct gh_resp r0 = r;
		char msg[200];
		gh_message(&r0, msg, sizeof msg);
		bool gone = false;
		if (!works && gist_id[0]) {                       /* no orphan: the gist goes again (best effort) */
			char gp[96];
			snprintf(gp, sizeof gp, "/gists/%s", gist_id);
			struct gh_resp rd;
			resp_init(&rd);
			gone = !gh_https("DELETE", GH_API, gp, t->token, false, NULL, &rd, 30000) && rd.status == 204;
		}
		explicit_bzero(t, sizeof *t);
		if (st == 401) tok_forget();
		if (hr == -2) return refuse(GH_FAILED, "failed", "the issue did not fit in its buffer");
		if (hr) return unreachable(&r0);
		if (st == 401) return refuse(GH_NO_LOGIN, "login-expired", "GitHub no longer accepts the module's login: log in again");
		return refuse(GH_FAILED, "issue-refused", "GitHub refused the issue (HTTP %d%s%s)%s", st, msg[0] ? ": " : "", msg,
			      works ? "" : gone ? "; the gist was deleted again" : "; the gist could not be deleted: it stays secret, remove it on GitHub");
	}
	explicit_bzero(t, sizeof *t);
	last_write(whash, issue_url, number, works ? NULL : gist_url);
	head(true, "posted");
	sb_puts(&g_o, ",\"issue\":{\"url\":");
	omng_json_str(&g_o, issue_url);
	sb_printf(&g_o, ",\"number\":%lld}", (long long)number);
	sb_puts(&g_o, ",\"gist\":");
	if (!works) {
		sb_puts(&g_o, "{\"url\":");
		omng_json_str(&g_o, gist_url);
		sb_puts(&g_o, ",\"public\":false}");
	} else sb_puts(&g_o, "null");
	sb_puts(&g_o, ",\"report\":null");
	put_str("model_report_source", source);
	return done(GH_OK);
#undef MFAIL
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
	memset(&t, 0, sizeof t);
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
	if (gh_model_kind(in)) return cmd_submit_model(in, &c, &m, &t, dry, whash);   /*@ W1446 RP: no archive, its own texts */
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
	char desc[200];
	snprintf(desc, sizeof desc, "Peter-Pon %s report (%s)", strcmp(in->kind, "bug") ? "suggestion" : "bug",
		 m.rev[0] ? m.rev : "revision unknown");
	gist_head(&jb, desc);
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
	if (gh_model_kind(in)) {
		/*@ W1446 RP: the by-hand route of a model report — the prefilled issue (never the document or the data in a URL), and
		 * what the owner adds himself: the document's text, or the files to attach */
		char why[300];
		const char *source = NULL;
		if (!strcmp(in->kind, "model_works") && !model_doc(in, &source, why, sizeof why))
			return refuse(GH_FAILED, "model-report-missing", "%s", why);
		static char url[GH_URL_MAX + 512];
		strbuf ub;
		sb_init(&ub, url, sizeof url);
		bool cut = false;
		if (!gh_fallback_url(&ub, in, &m, &cut)) return refuse(GH_FAILED, "failed", "the new-issue link could not be built");
		head(true, "fallback");
		sb_puts(&g_o, ",\"new_issue_url\":");
		omng_json_str(&g_o, url);
		sb_printf(&g_o, ",\"url_bytes\":%u,\"body_cut\":%s", ub.len, cut ? "true" : "false");
		sb_puts(&g_o, ",\"labels\":[");
		gh_labels(&g_o, in);
		sb_putc(&g_o, ']');
		if (source) {
			put_str("how", "Open the link in a browser signed in to GitHub and paste the module's report (below) where the issue "
				"asks for it.");
			sb_puts(&g_o, ",\"document\":");
			omng_json_strn(&g_o, in->model_report, in->model_report_n);
			put_str("model_report_source", source);
		} else {
			put_str("how", "Open the link in a browser signed in to GitHub and attach the files below to the issue (drag them into "
				"its text box).");
			sb_puts(&g_o, ",\"files\":[");
			bool first = true;
			if (in->session[0]) { sb_puts(&g_o, "{\"name\":\"" GH_F_SESSION "\",\"path\":"); omng_json_str(&g_o, in->session); sb_putc(&g_o, '}'); first = false; }
			if (in->sealed[0]) { if (!first) sb_putc(&g_o, ','); sb_puts(&g_o, "{\"name\":\"" GH_F_SEALED "\",\"path\":"); omng_json_str(&g_o, in->sealed); sb_putc(&g_o, '}'); }
			sb_putc(&g_o, ']');
		}
		sb_puts(&g_o, ",\"report\":null");
		return done(GH_OK);
	}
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
	"usage: gh_issue status | reachable [--timeout S] | login start | login poll | logout | consent [--kind K]\n"
	"       gh_issue submit --input FILE|- [--dry-run | --detach] | fallback --input FILE|- [--detach]\n"
	"       gh_issue foreign put|done --input FILE|- | foreign clear | seal --in FILE --out FILE [--key PEM]\n"
	"The GitHub issue backend of the module (LuCI's report form and omng agent issue): a public issue on the project's\n"
	"repository linking a secret gist with the logger's report (no personal data) and the line details. Login: GitHub's device\n"
	"flow (login start, then login poll at its interval). One send at a time: --detach answers at once and runs it in the\n"
	"background; status reports the send (job). Every answer is one JSON object on stdout.\n"
	"kind (submit): bug, suggestion, model_works (the module's model report: no archive) or model_data (a foreign session the\n"
	"module exported without personal data, a sealed block, or both). foreign: the original ONT's OMCI frames in chunks, written\n"
	"as an OMCI log and exported by the logger without personal data. seal: a file encrypted to the project's key (only the\n"
	"project can open it; --key: another P-256 public key, for tests).\n"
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
	const char *verb = argv[1], *sub = NULL, *input = NULL, *seal_in = NULL, *seal_out = NULL, *seal_key = NULL, *consent_kind = NULL;
	bool dry = false, detach = false;
	int job_fd = -1;
	u32 timeout = 10;
	int i = 2;
	if ((!strcmp(verb, "login") || !strcmp(verb, "foreign")) && argc > 2 && argv[2][0] != '-') sub = argv[i++];
	for (; i < argc; i++) {
		if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { io_write_str(1, USAGE); return GH_OK; }
		if (!strcmp(argv[i], "--input") && i + 1 < argc) input = argv[++i];
		else if (!strcmp(argv[i], "--dry-run")) dry = true;
		else if (!strcmp(argv[i], "--in") && i + 1 < argc && !strcmp(verb, "seal")) seal_in = argv[++i];
		else if (!strcmp(argv[i], "--out") && i + 1 < argc && !strcmp(verb, "seal")) seal_out = argv[++i];
		else if (!strcmp(argv[i], "--key") && i + 1 < argc && !strcmp(verb, "seal")) seal_key = argv[++i];
		else if (!strcmp(argv[i], "--kind") && i + 1 < argc && !strcmp(verb, "consent")) consent_kind = argv[++i];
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
	if (!strcmp(verb, "consent")) return cmd_consent(consent_kind);
	if (!strcmp(verb, "reachable")) { wd_arm(timeout + 20); return cmd_reachable(timeout); }
	if (!strcmp(verb, "logout")) return cmd_logout();
	if (!strcmp(verb, "login")) {
		wd_arm(60);
		if (sub && !strcmp(sub, "start")) return cmd_login_start();
		if (sub && !strcmp(sub, "poll")) return cmd_login_poll();
		return usage_err("login takes start or poll%s", NULL);
	}
	if (!strcmp(verb, "seal")) return cmd_seal(seal_in, seal_out, seal_key);
	if (!strcmp(verb, "foreign")) {
		if (sub && !strcmp(sub, "clear")) return cmd_foreign_clear();
		if (sub && (!strcmp(sub, "put") || !strcmp(sub, "done"))) {
			if (!input) return usage_err("foreign %s needs --input FILE (or - for standard input)", sub);
			return !strcmp(sub, "put") ? cmd_foreign_put(input) : cmd_foreign_done(input);   /* (bounded by their children's deadlines) */
		}
		return usage_err("foreign takes put, done or clear%s", NULL);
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
