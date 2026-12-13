/* SPDX-License-Identifier: GPL-2.0-only */
/*@ hook_test.c — TEST ONLY (TASKS #608; TASKS #632 step 3): OUR omcid's OMCI hook (lib_hook in-process until step 3, omcid's own
 * code since — src/omcid/omcid_hook.c, omio_init in omcid_sys_hook.c), and its routing of exactly the two OMCI ioctls through it.
 *
 *   build/mips/omcid_hook_test <empty work dir>          (qemu-mips; make test-omcid-hook)
 *
 * Linked from the DAEMON's own objects — omcid_api.c (dev_ctl, dev_ioctl, omci_tx, omci_rx_event, omci_rx_optic_event,
 * omci_ctx_open), omcid_hook.c / omcid_sys_hook.c / omcid_sys_crash.c (the hook and its OMCI counters,
 * src/common/omci_counters.h) — with
 * two link-time wraps that play the outside world:
 *   ioctl        THE DRIVER: every request on the four GPON fds is logged as the driver receives it (fd, id, the
 *                   12-byte exchange header, the first 64 payload bytes); a READ-direction id (_IOC dir 2: both event
 *                   FIFOs) pops the staged element, the send id answers the staged rc, anything else 0
 *   open         /dev/onu0, /dev/optic0 -> fake fds 50..53; /var/run/omci-ng/<f> -> <work dir>/<f> (omcid's own log, which
 *                   omcid creates — rename / unlink / mkdir of that directory are moved to the work dir too; TASKS
 *                   #632 W832: the hook maps no file any more — its counters are omcid's memory, read with omio_counters())
 * Every check is named (FAIL <name>); rc 0 all pass, 1 a failure, 2 broken probe. Mutants: hooktest/mutate_hook.py.
 * The scenarios:
 *   init     omio_init() (what omcid's main calls first): the OMCI counters count this omcid (attaches 1; TASKS #632 W832: no
 *            stats page to map — N2.3: no cfg page; N2.6: no recording ring, omcid's own log is created at its first record),
 *            and installs the crash fail-fast for SIGSEGV/SIGBUS/SIGILL/SIGFPE/SIGABRT (SA_SIGINFO, not SIG_DFL)
 *   tx       omci_tx of an error answer: the driver receives the exchange the vendor omcid hands its ioctl ({0, 48, p} ->
 *            {u32 44; message}) UNCHANGED (TASKS #672, W975: no policy stage rewrites an answer any more — result 4 stays 4);
 *            the counters count it upstream, omcid's log (created by this first record) records it as sent, not CHANGED
 *   tx_inj   omci_tx of an answer whose transaction id is an injection id the OLT never sent: since TASKS #632 N2.4 the hook
 *            holds NOTHING (lib_hook's K40 is gone) — the driver gets it as any answer and the ring records it SENT; the hold
 *            is omcid's, on the frame's origin, before omci_tx is ever called (omcid_core.c core_send, OMCID-FIX(rmr injection
 *            answers held); omcid_test's cli golden)
 *   rx       omci_rx_event of a MIB reset request: the driver is asked with {0, 1992, p}; the frame reaches omcid; the
 *            counters count it downstream (mib_reset 1), the log records it (origin: the OLT)
 *   rx_ext   (TASKS #632 N2.6) an extended message of 60 bytes through omci_rx_event: the log keeps it whole, flagged extended
 *   bypass   the optic event FIFO pop, a read and a write of other ids — each carrying bytes the hook WOULD count or
 *            record (an OMCI element, an error answer): the driver gets them unchanged and the counters and
 *            the ring are byte-identical before and after (nothing but the two ids reaches the hook)
 *   order    the two hooked ioctls reach the driver ONCE each (the hook adds no ioctl of its own)
 *   counts   (TASKS #632 step 3, W830) omcid.json's `omci` counts — the monitor's liveness signal — after each scenario: the
 *            answers the driver took, the OLT's messages and requests, a send the driver refused (send_failed, not an
 *            answer), a Start software download; and nothing for the bypassed ids
 *   page     (TASKS #632 step 3: omio_test's stats-page cases, moved with the code) the OMCI counters' counting (the stats
 *            page's rule; omcid's memory since W832): the struct's shape, every counter a message moves, the send / receive
 *            counts, the error ring and its wrap; W832: the restore (an earlier omcid's counts added) and the clock word
 * (TASKS #672, W975: `p0` — the OLT-G / MIB-reset verdict omio_on_recv gave the policy stage and the recipe triggers — went with
 *  them; the floor rule the tx scenario rewrote with is gone too.)
 */
#include "omcid.h"
#include "base/base.h"
#include "str/str.h"
#include "arena/arena.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <sys/stat.h>
#include "omci_counters.h"
#include "omcid_hook.h"
#include "pol/pol_det.h"       /* POL_DET_STALL_MS: the detectors' silence */
#include "omcid_rbjson.h"
#include "omci_log.h"
#include "omci_keep.h"         /* the kept logs omcid writes beside its log */ /*@ TASKS #737 */
#include "omcid_ubusapi.h"   /*@ omcid_api_facts_render: omcid.json `omci` (TASKS #632 step 3) */
#include "omcid_detect.h"    /*@ the detectors' seed across a restart (TASKS #632 W832) */
#include "../../../tests/wrap_musl.h"            /*@ the fakes below wrap musl's functions (TASKS #608 (2), W833) */

/*@ TASKS #632 step 3: omcid.json's `omci` counts as omcid renders them (omcid_ubusapi.c omcid_api_facts_render) */
struct ocounts { u32 down, req, ans, fail, dls, dle; };
static bool okey(const char *o, const char *key, u32 *v)
{
	const char *p = strstr(o, key);
	u32 x = 0;
	if (!p) return false;
	for (p += strlen(key); *p >= '0' && *p <= '9'; p++) x = x * 10u + (u32)(*p - '0');
	*v = x;
	return true;
}
static bool omci_counts(const struct mib *m, struct ocounts *c)
{
	static char b[4096];
	strbuf sb;
	const char *o;
	sb_init(&sb, b, sizeof b);
	omcid_api_facts_text(&sb, m);
	o = strstr(b, "\"omci\":{\"down\":");
	return o && okey(o, "\"down\":", &c->down) && okey(o, "\"requests\":", &c->req) && okey(o, "\"answers\":", &c->ans) &&
	       okey(o, "\"send_failed\":", &c->fail) && okey(o, "\"start\":", &c->dls) && okey(o, "\"end\":", &c->dle);
}

static int fails, checks;
#define CHECK(name, cond) do { checks++; if (!(cond)) { fails++; dprintf(1, "FAIL %s\n", name); } \
			       else dprintf(1, "ok   %s\n", name); } while (0)

/* ---- the world ---- */
#define FD_ONU 50
#define FD_ONU_EV 51
#define FD_OPTIC 52
#define FD_OPTIC_EV 53
static const char *workdir;

struct call {
	int fd;
	u32 req;
	s32 error;
	u32 length;
	const void *p;
	u32 n;
	u8 in[64];
};
static struct call calls[64];
static u32 ncalls;
static u8 staged[2048];
static u32 staged_len;
static int send_rc;


/*@ /var/run/omci-ng[/<f>] -> <work dir>[/<f>] (TASKS #632 N2.6: omcid's log is created there by omcid_sys_log.c) */
static const char *in_work(const char *path, char *p, u32 cap)
{
	static const char run[] = "/var/run/omci-ng";
	if (!str_startswith(path, run)) return path;
	snprintf(p, cap, "%s%s", workdir, path + sizeof run - 1);
	return p;
}

static int fake_rename(const char *a, const char *b)
{
	char p[512], q[512];
	return WM_REAL_RENAME(in_work(a, p, sizeof p), in_work(b, q, sizeof q));
}

static int fake_unlink(const char *a)
{
	char p[512];
	return WM_REAL_UNLINK(in_work(a, p, sizeof p));
}

static int fake_mkdir(const char *a, int mode)
{
	char p[512];
	return WM_REAL_MKDIR(in_work(a, p, sizeof p), mode);
}

static int fake_stat(const char *a, struct stat *st)
{
	char p[512];
	return WM_REAL_STAT(in_work(a, p, sizeof p), st);
}

static int fake_open(const char *path, int flags, int mode)
{
	static const char run[] = "/var/run/omci-ng/";
	char p[512];
	if (!strcmp(path, OMCID_DEV_ONU)) return (flags & O_NONBLOCK) ? FD_ONU_EV : FD_ONU;
	if (!strcmp(path, OMCID_DEV_OPTIC)) return (flags & O_NONBLOCK) ? FD_OPTIC_EV : FD_OPTIC;
	if (str_startswith(path, run)) {
		snprintf(p, sizeof p, "%s/%s", workdir, path + sizeof run - 1);
		return WM_REAL_OPEN(p, flags, mode);
	}
	return WM_REAL_OPEN(path, flags, mode);
}

static int fake_ioctl(int fd, u32 req, void *arg)
{
	struct gpon_exchange *x = arg;
	struct call *c;
	if (fd < FD_ONU || fd > FD_OPTIC_EV)
		return WM_REAL_IOCTL(fd, req, arg);
	c = ncalls < 64 ? &calls[ncalls] : NULL;
	ncalls++;
	if (c) {
		memset(c, 0, sizeof *c);
		c->fd = fd;
		c->req = req;
		c->error = x->error;
		c->length = x->length;
		c->p = x->p_data;
		c->n = x->length < 64u ? x->length : 64u;
		if (x->p_data && (req >> 29) != 2u) memcpy(c->in, x->p_data, c->n);
	}
	if (req == OMIO_IOC_SEND)
		return send_rc;
	if ((req >> 29) == 2u) {                             /* a read: the staged element, once */
		u32 n = staged_len < x->length ? staged_len : x->length;
		if (!staged_len) {
			x->error = -1;
			x->length = 0;
			return 0;
		}
		memcpy(x->p_data, staged, n);
		x->length = n;
		x->error = 0;
		staged_len = 0;
		return 0;
	}
	return 0;
}

/* ---- omcid's files, read back ---- */
static int get_file(const char *name, void *b, u32 n)
{
	char p[512];
	long r;
	int fd;
	u32 got = 0;
	snprintf(p, sizeof p, "%s/%s", workdir, name);
	fd = WM_REAL_OPEN(p, O_RDONLY, 0);
	if (fd < 0) return -1;
	while (got < n && (r = read(fd, (u8 *)b + got, n - got)) > 0) got += (u32)r;
	close(fd);
	return got == n ? 0 : -1;
}

static struct omio_stats pg __attribute__((aligned(8)));
static u8 lg[OLOG_FILE_BYTES] __attribute__((aligned(8)));       /*@ omcid's log as read back (TASKS #632 N2.6) */
static u8 lbuf[OLOG_FILE_BYTES] __attribute__((aligned(8)));
static bool have_log;

static int snap(void)
{
	have_log = get_file("omci.log", lg, sizeof lg) == 0;
	memcpy(&pg, omio_counters(), sizeof pg);      /*@ omcid's OMCI counters (the stats page file until TASKS #632 W832) */
	return 0;
}

/* the log's records written so far, and its newest record into *e (false: no log, or no record) */
static u32 log_head(void)
{
	return have_log ? ((const struct olog_hdr *)(const void *)lg)->head : 0u;
}

static bool last_rec(struct olog_entry *e)
{
	struct olog_view v;
	u32 cur = 0;
	bool any = false;
	if (!have_log || olog_snapshot(lg, sizeof lg, lbuf, sizeof lbuf, &v)) return false;
	while (olog_next(&v, &cur, e) > 0) any = true;
	if (any) {                                           /* (the walk left *e on its last success) */
		cur = 0;
		while (olog_next(&v, &cur, e) > 0 && e->seq != v.head) {}
	}
	return any && e->seq == v.head;
}

/* ---- frames ---- */
static void baseline(u8 *f, u16 tci, u8 mt, u16 cls, u16 inst, const u8 *content, u32 clen)
{
	memset(f, 0, 48);
	f[0] = (u8)(tci >> 8); f[1] = (u8)tci; f[2] = mt; f[3] = 0x0A;
	f[4] = (u8)(cls >> 8); f[5] = (u8)cls; f[6] = (u8)(inst >> 8); f[7] = (u8)inst;
	if (content) memcpy(f + 8, content, clen);
	f[42] = 0x00; f[43] = 0x28;                       /* the trailer's length word (CPCS-UU/CPI 0) */
	/* bytes 44..47 = the MIC: omci_tx does not send it (omci_tx_wire_len 44), its value is irrelevant here */
}

static void element(u8 *e, u32 *n, const u8 *f, u32 flen)
{
	u32 len = flen + 4u;
	e[0] = 0; e[1] = 0; e[2] = 0; e[3] = 4;
	e[4] = (u8)(len >> 24); e[5] = (u8)(len >> 16); e[6] = (u8)(len >> 8); e[7] = (u8)len;
	memcpy(e + 8, e + 4, 4);
	memcpy(e + 12, f, flen);
	*n = 12u + flen;
}

static void stage(const u8 *e, u32 n)
{
	memcpy(staged, e, n);
	staged_len = n;
}


/* the kernel's view of one signal's disposition (sigaction with the old action only: musl reads the kernel's) */
static int disposition(int sig, struct sigaction *o) { return sigaction(sig, NULL, o); }

/*@ ---- page (TASKS #632 step 3, W830): omio_test.c's stats-page cases (shape, count, ring), moved with the code — the counting
 * is omcid_hook.c's (the stats page's rule, in omcid's memory since W832: src/common/omci_counters.h); the receive count is
 * omio_count_recv and the event verdict the hook's own omio_on_recv (one call, omio_on_recv_count, until step 3). */
static void pexpect(int cond, const char *name)
{
	checks++;
	if (!cond) {
		fails++;
		dprintf(1, "FAIL page.%s\n", name);
	} else {
		dprintf(1, "ok   page.%s\n", name);
	}
}

static void pg_put32(u8 *p, u32 v)
{
	p[0] = (u8)(v >> 24);
	p[1] = (u8)(v >> 16);
	p[2] = (u8)(v >> 8);
	p[3] = (u8)v;
}

static void pg_put16(u8 *p, u16 v)
{
	p[0] = (u8)(v >> 8);
	p[1] = (u8)v;
}

static void pg_baseline_send(u8 buf[64], const u8 msg[40])
{
	memset(buf, 0xA5, 64);
	pg_put32(buf, 44);
	memcpy(buf + 4, msg, 40);
	buf[44] = 0;
	buf[45] = 0;
	buf[46] = 0;
	buf[47] = 0x28;
}

static u32 pg_baseline_recv(u8 buf[96], const u8 *frame, u32 frame_len, u32 id)
{
	u32 hlen = frame_len + 4u;
	memset(buf, 0xA5, 96);
	pg_put32(buf, id);
	pg_put32(buf + 4, hlen);
	pg_put32(buf + 8, hlen);
	memcpy(buf + 12, frame, frame_len);
	return 8u + hlen;
}

/* ---------------------------------------------------------------------------------------- the OMCI counters */
static u32 pg_sum(const u32 *v, u32 n)
{
	u32 s = 0, i;
	for (i = 0; i < n; i++) s += v[i];
	return s;
}

/* every counter word, created_s and clock_s (the first two) excepted, summed: a message must move exactly the words named */
static u32 pg_page_total(const struct omio_stats *s)
{
	const u32 *w = (const u32 *)s;
	u32 i, tot = 0;
	for (i = 2; i < sizeof *s / 4u; i++) tot += w[i];
	return tot;
}

static void pg_test_stats_layout(void)
{
	static const u16 want[OMIO_ME_NAMED] = { OMIO_ME_LIST };
	u32 i, c, seen = 0;
	/*@ TASKS #632 W832: no file layout any more (the page's 1024-byte offsets are RETIRED with it) — what the code relies on:
	 * the two clock words first (pg_page_total), every other word a u32 counter, and the ring's 16-byte records */
	pexpect(offsetof(struct omio_stats, created_s) == 0 && offsetof(struct omio_stats, clock_s) == 4 &&
	       sizeof(struct omio_stats) % 4u == 0 && sizeof(struct omio_err) == 16 && sizeof(struct omio_dir_stats) == 54 * 4,
	       "stats: the clock words first, u32 words only");
	pexpect(OMIO_ME_SLOTS == 13 && OMIO_ME_CLASS_LIMIT > 268, "stats: 12 named slots + other");
	for (i = 1; i <= OMIO_ME_NAMED; i++)
		pexpect(omio_me_slot(want[i - 1]) == i, "stats: class -> slot (slot i = the i-th class of OMIO_ME_LIST)");
	/*@ every other class id, the whole u16 range, maps to slot 0 (TASKS #658, W907: checked against the list itself — omcid's
	 * slot -> class table, omio_me_class, had no reader but this test) */
	for (c = 0; c < 65536u; c++) {
		u32 sl = omio_me_slot((u16)c);
		if (sl) seen++;
		if (sl && (sl > OMIO_ME_NAMED || want[sl - 1] != c)) { pexpect(0, "stats: slot table maps an unlisted class"); break; }
	}
	pexpect(seen == OMIO_ME_NAMED, "stats: exactly the 12 listed classes have a slot");
	pexpect(OMIO_RESULT_ACTIONS == 0x37fc8350u, "stats: the result-bearing action set");
}

static void pg_msg(u8 *m, u8 mt, u8 dev, u16 cls, u8 b8)
{
	memset(m, 0, 48);
	m[2] = mt;
	m[3] = dev;
	pg_put16(m + 4, cls);
	m[8] = b8;
	m[10] = b8;          /* the extended format's result position */
}

static void pg_test_stats_count(void)
{
	static struct omio_stats s;
	u8 m[48], buf[96];
	u32 before, n, a;

	memset(&s, 0, sizeof s);
	s.clock_s = 1000;
	/* a downstream Set request on 171: action[8], arak[2] (AR only), me[171].set, last_s */
	pg_msg(m, OMIO_MT_AR | OMIO_ACT_SET, OMIO_DEV_BASE, 171, 0);
	omio_count(&s, OMIO_DIR_DOWN, m, 48);
	pexpect(s.dir[0].action[8] == 1 && s.dir[0].arak[2] == 1 && s.dir[0].last_s == 1000, "count: down set");
	pexpect(s.me[omio_me_slot(171)][OMIO_ME_SET] == 1, "count: me 171 set");
	pexpect(pg_page_total(&s) == 1000 + 3, "count: down set moves exactly 3 counters + last_s");
	/* create / delete on a listed class, set on an unlisted one -> other */
	pg_msg(m, OMIO_MT_AR | OMIO_ACT_CREATE, OMIO_DEV_BASE, 84, 0);
	omio_count(&s, OMIO_DIR_DOWN, m, 48);
	pg_msg(m, OMIO_MT_AR | OMIO_ACT_DELETE, OMIO_DEV_BASE, 84, 0);
	omio_count(&s, OMIO_DIR_DOWN, m, 48);
	pg_msg(m, OMIO_MT_AR | OMIO_ACT_SET, OMIO_DEV_BASE, 309, 0);
	omio_count(&s, OMIO_DIR_DOWN, m, 48);
	pexpect(s.me[omio_me_slot(84)][OMIO_ME_CREATE] == 1 && s.me[omio_me_slot(84)][OMIO_ME_DELETE] == 1, "count: me 84 create/delete");
	pexpect(s.me[0][OMIO_ME_SET] == 1, "count: unlisted class -> other");
	/* a get request counts the action only */
	before = pg_page_total(&s);
	pg_msg(m, OMIO_MT_AR | OMIO_ACT_GET, OMIO_DEV_BASE, 256, 0);
	omio_count(&s, OMIO_DIR_DOWN, m, 48);
	pexpect(pg_page_total(&s) == before + 2 && s.dir[0].action[9] == 1, "count: get request = action + arak only");
	/* MIB reset / upload requests on class 2 (and not on another class) */
	s.clock_s = 1002;
	pg_msg(m, OMIO_MT_AR | OMIO_ACT_RESET, OMIO_DEV_BASE, 2, 0);
	omio_count(&s, OMIO_DIR_DOWN, m, 48);
	pg_msg(m, OMIO_MT_AR | OMIO_ACT_MIB_UPLOAD, OMIO_DEV_BASE, 2, 0);
	omio_count(&s, OMIO_DIR_DOWN, m, 48);
	pg_msg(m, OMIO_MT_AR | OMIO_ACT_MIB_UPLOAD, OMIO_DEV_BASE, 256, 0);
	omio_count(&s, OMIO_DIR_DOWN, m, 48);
	pexpect(s.mib_reset == 1 && s.mib_reset_last_s == 1002 && s.mib_upload == 1 && s.mib_upload_last_s == 1002,
	       "count: MIB reset / upload on class 2 only");
	/* upstream responses: result histogram, the error column for create/delete/set, nothing for 13 */
	s.clock_s = 1004;
	pg_msg(m, OMIO_MT_AK | OMIO_ACT_SET, OMIO_DEV_BASE, 171, 0);
	omio_count(&s, OMIO_DIR_UP, m, 48);
	pg_msg(m, OMIO_MT_AK | OMIO_ACT_CREATE, OMIO_DEV_BASE, 84, 3);
	omio_count(&s, OMIO_DIR_UP, m, 48);
	pg_msg(m, OMIO_MT_AK | OMIO_ACT_GET, OMIO_DEV_BASE, 256, 0x16);   /* reserved high bits ignored: result 6 */
	omio_count(&s, OMIO_DIR_UP, m, 48);
	pg_msg(m, OMIO_MT_AK | OMIO_ACT_MIB_UPLOAD, OMIO_DEV_BASE, 2, 5);  /* byte 8 is a count, not a result */
	omio_count(&s, OMIO_DIR_UP, m, 48);
	pexpect(s.dir[1].result[0] == 1 && s.dir[1].result[3] == 1 && s.dir[1].result[6] == 1 && pg_sum(s.dir[1].result, 16) == 3,
	       "count: up results by code, only result-bearing actions");
	pexpect(s.me[omio_me_slot(84)][OMIO_ME_ERR] == 1 && s.me[omio_me_slot(171)][OMIO_ME_ERR] == 0,
	       "count: me err column only on a non-zero result");
	pexpect(s.dir[1].arak[1] == 4 && s.dir[1].last_s == 1004 && s.dir[0].last_s == 1002, "count: up arak/last_s per direction");
	/* an AVC (AR=0, AK=0) upstream: arak[0], no result */
	pg_msg(m, 17, OMIO_DEV_BASE, 256, 7);
	omio_count(&s, OMIO_DIR_UP, m, 48);
	pexpect(s.dir[1].arak[0] == 1 && pg_sum(s.dir[1].result, 16) == 3, "count: a notification has no result");
	/* extended format: counted, result at byte 10 */
	pg_msg(m, OMIO_MT_AK | OMIO_ACT_SET, OMIO_DEV_EXT, 171, 0);
	m[8] = 0; m[9] = 1; m[10] = 4;
	omio_count(&s, OMIO_DIR_UP, m, 11);
	pexpect(s.dir[1].extended == 1 && s.dir[1].result[4] == 1 && s.me[omio_me_slot(171)][OMIO_ME_ERR] == 1,
	       "count: extended message, result at byte 10");
	pg_msg(m, OMIO_MT_AK | OMIO_ACT_SET, OMIO_DEV_EXT, 171, 0);
	before = pg_page_total(&s);
	omio_count(&s, OMIO_DIR_UP, m, 10);                              /* result byte not present */
	pexpect(pg_page_total(&s) == before + 3 && pg_sum(s.dir[1].result, 16) == 4, "count: no result byte, no result");
	/* short and foreign frames */
	before = pg_page_total(&s);
	omio_count(&s, OMIO_DIR_DOWN, m, 7);
	pg_msg(m, OMIO_MT_AR | OMIO_ACT_SET, 0x0C, 171, 0);
	omio_count(&s, OMIO_DIR_DOWN, m, 48);
	pexpect(s.short_msg == 1 && s.other_dev == 1 && pg_page_total(&s) == before + 2, "count: short / other device only");
	/* all 32 actions land in their own slot */
	memset(&s, 0, sizeof s);
	for (a = 0; a < 32; a++) {
		pg_msg(m, (u8)(OMIO_MT_AR | a), OMIO_DEV_BASE, 999, 0);
		for (n = 0; n <= a; n++) omio_count(&s, OMIO_DIR_UP, m, 48);
	}
	for (a = 0; a < 32; a++)
		if (s.dir[1].action[a] != a + 1) { pexpect(0, "count: action slot"); break; }
	pexpect(pg_sum(s.dir[1].action, 32) == 528 && s.dir[0].action[0] == 0, "count: action histogram sums");

	/* the send exchange: {u32 length; message}, the shorter of length word and exchange */
	memset(&s, 0, sizeof s);
	pg_msg(m, OMIO_MT_AK | OMIO_ACT_SET, OMIO_DEV_BASE, 171, 2);
	pg_baseline_send(buf, m);
	omio_count_send(&s, buf, 48);
	pexpect(s.dir[1].action[8] == 1 && s.dir[1].result[2] == 1, "count_send: counted as upstream");
	pg_put32(buf, 5);                                                  /* length word says 5: short */
	omio_count_send(&s, buf, 48);
	omio_count_send(&s, buf, 3);                                    /* no length word at all: ignored */
	omio_count_send(NULL, buf, 48);
	pexpect(s.short_msg == 1 && s.dir[1].action[8] == 1, "count_send: short / absent");

	/* the receive path counts every id-4 message once, events or not, and nothing else */
	memset(&s, 0, sizeof s);
	pg_msg(m, OMIO_MT_AR | OMIO_ACT_RESET, OMIO_DEV_BASE, 2, 0);
	n = pg_baseline_recv(buf, m, 48, OMIO_EV_RX);
	omio_count_recv(&s, buf, n);
	pexpect(s.mib_reset == 1 && s.dir[0].action[15] == 1, "recv_count: MIB reset counted");
	pg_msg(m, OMIO_MT_AR | OMIO_ACT_SET, OMIO_DEV_EXT, 171, 0);
	n = pg_baseline_recv(buf, m, 48, OMIO_EV_RX);
	omio_count_recv(&s, buf, n);
	pexpect(s.dir[0].extended == 1, "recv_count: extended counted");
	n = pg_baseline_recv(buf, m, 48, 11);
	omio_count_recv(&s, buf, n);
	pexpect(pg_sum(s.dir[0].action, 32) == 2 && s.dir[1].action[8] == 0,
	       "recv_count: other fifo ids are not counted");
	n = pg_baseline_recv(buf, m, 4, OMIO_EV_RX);                       /* a 4-byte frame: payload 8 < 12 */
	omio_count_recv(&s, buf, n);
	pexpect(s.short_msg == 1, "recv_count: short payload counted short");
	n = pg_baseline_recv(buf, m, 6, OMIO_EV_RX);                       /* a 6-byte frame */
	omio_count_recv(&s, buf, n);
	pexpect(s.short_msg == 2, "recv_count: short frame counted short");
	omio_count_recv(NULL, buf, n);
	pexpect(s.short_msg == 2, "recv_count: NULL stats is allowed");
}

/* the error ring (omio.h struct omio_err): which responses write a record, the record's words, the wrap */
static void pg_test_stats_ring(void)
{
	static struct omio_stats s;
	u8 m[48];
	u32 before, a;

	memset(&s, 0, sizeof s);
	s.clock_s = 500;
	pg_msg(m, OMIO_MT_AK | OMIO_ACT_CREATE, OMIO_DEV_BASE, 84, 3);
	pg_put16(m + 6, 0x0102);
	omio_count(&s, OMIO_DIR_UP, m, 48);
	pexpect(s.err_head == 1 && s.err[0].seq == 2 && s.err[0].clock_s == 500 && s.err[0].me == (84u << 16 | 0x0102u) &&
	       s.err[0].info == (OMIO_DIR_UP << 16 | 4u << 8 | 3u), "ring: an upstream error response writes record 0");
	before = pg_page_total(&s);
	pg_msg(m, OMIO_MT_AK | OMIO_ACT_SET, OMIO_DEV_BASE, 171, 0);        /* result 0: no record */
	omio_count(&s, OMIO_DIR_UP, m, 48);
	pg_msg(m, OMIO_MT_AR | OMIO_ACT_SET, OMIO_DEV_BASE, 171, 3);        /* a request: byte 8 is not a result */
	omio_count(&s, OMIO_DIR_DOWN, m, 48);
	pg_msg(m, OMIO_MT_AK | OMIO_ACT_MIB_UPLOAD, OMIO_DEV_BASE, 2, 5);   /* not a result-bearing action */
	omio_count(&s, OMIO_DIR_UP, m, 48);
	pg_msg(m, 17, OMIO_DEV_BASE, 256, 7);                               /* a notification */
	omio_count(&s, OMIO_DIR_UP, m, 48);
	/* up set r0: action, arak, result[0] · down set request: action, arak, me.set, last_s 0 -> 500 · upload, AVC: 2 each */
	pexpect(s.err_head == 1 && pg_page_total(&s) == before + 3 + 3 + 500 + 2 + 2, "ring: only non-zero results write a record");
	/* extended format (result at byte 10), downstream direction, result's high nibble ignored */
	s.clock_s = 502;
	pg_msg(m, OMIO_MT_AK | OMIO_ACT_GET, OMIO_DEV_EXT, 7, 0);
	pg_put16(m + 6, 1);
	m[10] = 0x96;
	omio_count(&s, OMIO_DIR_DOWN, m, 11);
	pexpect(s.err_head == 2 && s.err[1].seq == 4 && s.err[1].me == (7u << 16 | 1u) &&
	       s.err[1].info == (OMIO_DIR_DOWN << 16 | 9u << 8 | 6u) && s.err[1].clock_s == 502,
	       "ring: extended downstream response, result from byte 10");
	/* 40 records: record n in slot n % 16 with seq 2n+2; the ring never grows past its 16 slots */
	memset(&s, 0, sizeof s);
	for (a = 0; a < 40; a++) {
		s.clock_s = 1000 + a;
		pg_msg(m, OMIO_MT_AK | OMIO_ACT_SET, OMIO_DEV_BASE, (u16)(300 + a), (u8)(1 + a % 15));
		omio_count(&s, OMIO_DIR_UP, m, 48);
	}
	before = 1;
	for (a = 24; a < 40; a++) {
		const struct omio_err *e = &s.err[a % OMIO_ERR_SLOTS];
		before &= e->seq == 2 * a + 2 && e->clock_s == 1000 + a && e->me == (300 + a) << 16 && (e->info & 0xff) == 1 + a % 15;
	}
	pexpect(s.err_head == 40 && before, "ring: after wrapping, slot n % 16 holds record n");
	pexpect(pg_sum(s.dir[1].result + 1, 15) == s.err_head, "ring: one record per counted error response");
}

/*@ TASKS #632 W832: the restore rule (omio_counters_add — what an omcid adds at its start from the previous omcid's document)
 * and the clock word, on the daemon's own code */
static void pg_test_counters_restore(void)
{
	static struct omio_stats c, p, c0;
	static const u8 msgs[][3] = { { OMIO_MT_AR | OMIO_ACT_CREATE, OMIO_DEV_BASE, 0 }, { OMIO_MT_AK | OMIO_ACT_SET, OMIO_DEV_BASE, 3 },
				      { OMIO_MT_AR | OMIO_ACT_RESET, OMIO_DEV_EXT, 0 }, { OMIO_MT_AK | OMIO_ACT_CREATE, OMIO_DEV_BASE, 4 } };
	u8 m[48];
	u32 i, ok = 1;
	const u32 *wc, *wp, *w0;
	memset(&c, 0, sizeof c);
	memset(&p, 0, sizeof p);
	c.clock_s = 300;
	p.clock_s = 100;
	for (i = 0; i < ARRAY_LEN(msgs); i++) {           /* both sides count real messages (every kind of word moves) */
		pg_msg(m, msgs[i][0], msgs[i][1], i & 1u ? 171 : 2, msgs[i][2]);
		omio_count(&c, i & 1u ? OMIO_DIR_UP : OMIO_DIR_DOWN, m, 48);
		p.clock_s++;
		omio_count(&p, i & 1u ? OMIO_DIR_DOWN : OMIO_DIR_UP, m, 48);
		omio_count(&p, OMIO_DIR_UP, m, 48);
	}
	c.created_s = 290; c.attaches = 1; c.send_fail = 1;
	c.other_dev = 2; c.mib_upload_last_s = 350;           /* non-zero on BOTH sides: a sum, a max and an overwrite all differ */
	p.created_s = 20; p.attaches = 2; p.send_fail = 7; p.other_dev = 3; p.short_msg = 4;
	p.mib_upload = 9; p.mib_upload_last_s = 400;          /* a stamp LATER than this omcid's: the later one stays */
	c0 = c;
	omio_counters_add(&c, &p);
	wc = (const u32 *)(const void *)&c; wp = (const u32 *)(const void *)&p; w0 = (const u32 *)(const void *)&c0;
	for (i = 0; i < offsetof(struct omio_stats, err_head) / 4u; i++) {
		u32 off = i * 4u, want = w0[i] + wp[i];
		bool stamp = off == offsetof(struct omio_stats, mib_reset_last_s) || off == offsetof(struct omio_stats, mib_upload_last_s) ||
			     off == offsetof(struct omio_stats, dir[0].last_s) || off == offsetof(struct omio_stats, dir[1].last_s);
		if (off == offsetof(struct omio_stats, created_s)) want = 20;
		else if (off == offsetof(struct omio_stats, clock_s)) want = w0[i];
		else if (stamp) want = w0[i] > wp[i] ? w0[i] : wp[i];
		if (wc[i] != want) { ok = 0; dprintf(1, "     restore: word %u (offset %u) %u, want %u\n", i, off, wc[i], want); }
	}
	pexpect(ok, "restore: every counter summed, created_s the earlier, a stamp the later, the clock word this omcid's");
	pexpect(c.attaches == 3 && c.mib_upload_last_s == 400 && c.dir[OMIO_DIR_DOWN].last_s == 300,
	        "restore: attaches 1 + 2, the later stamps");
	pexpect(c.err_head == c0.err_head && !memcmp(c.err, c0.err, sizeof c.err) && c0.err_head == 2u,
	        "restore: this omcid's own error ring is kept (it has a record)");
	memset(&c, 0, sizeof c);
	omio_counters_add(&c, &p);
	pexpect(c.err_head == p.err_head && p.err_head >= 2u && !memcmp(c.err, p.err, sizeof c.err),
	        "restore: the previous omcid's error ring is taken while this one has none");
	c0 = c;
	omio_counters_add(&c, NULL);
	omio_counters_add(NULL, &p);
	pexpect(!memcmp(&c, &c0, sizeof c), "restore: NULL changes nothing");
}

/*@ TASKS #632 W832 — the detectors' seed across an omcid restart (N2.7's "restart together": omcid and omci_ngd restarted while
 * the OLT's session goes on): the seed reads omcid's OWN counters at its first tick — the previous omcid's, restored from its
 * document — as it read the stats page's past until W832. Without a past (this test's counters have every stamp 0: no clock was
 * set) nothing is seeded; with the previous omcid's restored, the provider counts as heard and the 70-s silence runs from the
 * seed. Run before pg_test_counters_clock (which moves the clock and the counters). */
static void det_facts(char *b, u32 cap)
{
	struct omcid_rbjson j;
	strbuf sb;
	sb_init(&sb, b, cap);
	sb_putc(&sb, '{');
	omcid_det_facts(omcid_rbjson_init(&j, &sb, false));
	sb_putc(&sb, '}');
}
static void pg_test_seed_restart(void)
{
	static struct omio_stats prev;
	static char b[512];
	omcid_det_init();
	(void)omcid_det_tick(1000u);
	det_facts(b, sizeof b);
	pexpect(omio_counters()->dir[OMIO_DIR_DOWN].last_s == 0 && strstr(b, "\"down_seen\":false") != NULL,
	        "seed: no past (every stamp 0) -> the provider is not counted as heard");
	memset(&prev, 0, sizeof prev);
	prev.dir[OMIO_DIR_DOWN].last_s = 50;                      /* the previous omcid heard the OLT */
	prev.dir[OMIO_DIR_DOWN].action[OMIO_ACT_CREATE] = 2;
	prev.me[omio_me_slot(268)][OMIO_ME_CREATE] = 2;           /* and the provider made two GEM ports */
	prev.attaches = 1;
	omio_counters_restore(&prev);
	omcid_det_init();                                         /* the new omcid's detectors */
	(void)omcid_det_tick(2000u);
	det_facts(b, sizeof b);
	pexpect(strstr(b, "\"down_seen\":true") != NULL && strstr(b, "\"stalls\":0") != NULL,
	        "seed: the previous omcid's restored counters -> heard (down_seen), no stall yet");
	(void)omcid_det_tick(2000u + POL_DET_STALL_MS - 1u);
	det_facts(b, sizeof b);
	pexpect(strstr(b, "\"stalls\":0") != NULL, "seed: the silence counts from the seed (1 ms short of the stall time: none)");
	(void)omcid_det_tick(2000u + POL_DET_STALL_MS);
	det_facts(b, sizeof b);
	pexpect(strstr(b, "\"stalls\":1") != NULL, "seed: the stall time of silence after the seed -> one stall");
}

/* the clock word and the restore on omcid's OWN counters (omio_counters_clock / omio_counters_restore), last: they move them */
static void pg_test_counters_clock(void)
{
	static struct omio_stats prev, before;
	memcpy(&before, omio_counters(), sizeof before);
	omio_counters_clock(7999u);
	pexpect(omio_counters()->clock_s == 7u && omio_counters()->created_s == (before.created_s ? before.created_s : 7u),
	        "clock: seconds of the loop's ms, created_s from the first call");
	omio_counters_clock(12000u);
	pexpect(omio_counters()->clock_s == 12u && omio_counters()->created_s == (before.created_s ? before.created_s : 7u),
	        "clock: moves, created_s stays");
	memset(&prev, 0, sizeof prev);
	prev.attaches = 4;
	prev.mib_reset = 2;
	prev.created_s = 3;
	omio_counters_restore(&prev);
	pexpect(omio_counters()->attaches == before.attaches + 4u && omio_counters()->mib_reset == before.mib_reset + 2u &&
	        omio_counters()->created_s == 3u, "restore: omcid's own counters continue from the previous omcid's");
}

int main(int argc, char **argv)
{
	static struct omci_ctx ctx;
	static struct mib mib;
	struct ocounts oc;
	static u8 f[48], e[128], out[OMCI_FRAME_MAX];
	u32 n = 0, id = 0, olen = 0, i, base;
	int rc;
	struct olog_entry r;

	if (argc < 2) {
		dprintf(1, "hook_test: BROKEN PROBE: usage: omcid_hook_test <work dir>\n");
		return 2;
	}
	workdir = argv[1];

	/* ---- init: exactly what omcid's main does first ---- */
	omio_init();
	if (snap()) { dprintf(1, "hook_test: BROKEN PROBE: cannot read the files back\n"); return 2; }
	CHECK("init.counters_count_this_omcid", pg.attaches == 1u);
	{
		static const int crash[] = { 11, 10, 4, 8, 6 };
		int ok = 1;
		for (i = 0; i < 5; i++) {
			struct sigaction o;
			memset(&o, 0, sizeof o);
			if (disposition(crash[i], &o) != 0 || o.sa_handler == SIG_DFL || o.sa_handler == SIG_IGN || !(o.sa_flags & SA_SIGINFO))
				ok = 0;
		}
		CHECK("init.failfast_installed_for_the_five_crash_signals", ok);
	}
	rc = omci_ctx_open(&ctx, &mib);
	CHECK("init.ctx_open_on_the_fake_driver", rc == 0 && ctx.onu_fd == FD_ONU && ctx.onu_fd_nfc == FD_ONU_EV);
	if (rc) return 1;

	/* ---- tx: an error answer, through omci_tx ---- */
	{
		static const u8 res4[] = { 0x04 };
		baseline(f, 0x1234, 0x20 | 8, 309, 1, res4, 1);   /* Set response, AK, result 4 */
		ncalls = 0;
		send_rc = 0;
		rc = omci_tx(&ctx, f, 48);
		CHECK("tx.omci_tx_rc0", rc == 0);
		CHECK("tx.one_send_reached_the_driver", ncalls == 1 && calls[0].req == OMIO_IOC_SEND && calls[0].fd == FD_ONU);
		CHECK("tx.exchange_header_is_the_vendors", ncalls >= 1 && calls[0].error == 0 && calls[0].length == 48u &&
		      calls[0].p != NULL);
		CHECK("tx.length_word_44", ncalls >= 1 && calls[0].in[0] == 0 && calls[0].in[1] == 0 && calls[0].in[2] == 0 &&
		      calls[0].in[3] == 44);
		CHECK("tx.passed_unchanged_result_4", ncalls >= 1 && !memcmp(calls[0].in + 4, f, 44));
		snap();
		CHECK("tx.counted_upstream", pg.dir[1].action[8] == 1u && pg.dir[1].result[4] == 1u && pg.dir[0].arak[2] == 0u);
		CHECK("tx.log_created_by_omcid", have_log && olog_check(lg, sizeof lg) == 0 &&
		      ((const struct olog_hdr *)(const void *)lg)->enabled == 1u);
		CHECK("tx.recorded_as_sent", log_head() == 1u && last_rec(&r) && r.dir == OMIO_DIR_UP && !(r.flags & (OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL)) &&
		      r.len == 44u && r.msg[8] == 4 && !r.before);
		CHECK("counts.tx_one_answer", omci_counts(&mib, &oc) && oc.ans == 1u && oc.down == 0u && oc.fail == 0u);
	}

	/*@ ---- tx_inj: an answer to an injection id the OLT never sent — the hook holds nothing since TASKS #632 N2.4 ---- */
	{
		static const u8 ok0[] = { 0x00 };
		baseline(f, 0xFE01, 0x20 | 8, 171, 1, ok0, 1);
		ncalls = 0;
		base = log_head();
		rc = omci_tx(&ctx, f, 48);
		snap();
		CHECK("tx_inj.sent_rc0", rc == 0);
		CHECK("tx_inj.reached_the_driver_once", ncalls == 1 && calls[0].req == OMIO_IOC_SEND);
		CHECK("tx_inj.recorded_sent_not_dropped", log_head() == base + 1u && last_rec(&r) &&
		      !(r.flags & (OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL)) && !r.before);
		CHECK("counts.tx_inj_answer_counted", omci_counts(&mib, &oc) && oc.ans == 2u);
	}

	/*@ ---- tx_fail (TASKS #632 step 3): the driver refuses a send — a send_failed, never an answer ---- */
	{
		static const u8 ok0[] = { 0x00 };
		baseline(f, 0x1240, 0x20 | 9, 256, 0, ok0, 1);
		base = log_head();
		send_rc = -5;
		rc = omci_tx(&ctx, f, 48);
		send_rc = 0;
		snap();
		CHECK("counts.send_refused_is_send_failed", omci_counts(&mib, &oc) && oc.fail == 1u && oc.ans == 2u);
		CHECK("tx_fail.not_recorded", log_head() == base);   /*@ the recording holds what was SENT (W1008: was hook-equiv's) */
	}

	/* ---- rx: a MIB reset request through omci_rx_event ---- */
	{
		baseline(f, 0x0001, 0x40 | 15, 2, 0, NULL, 0);    /* MIB reset, AR */
		element(e, &n, f, 48);
		stage(e, n);
		ncalls = 0;
		base = log_head();
		rc = omci_rx_event(&ctx, &id, out, sizeof out, &olen);
		CHECK("rx.frame_reaches_omcid", rc == 1 && id == OMCID_EV_OMCI && olen == 48u && !memcmp(out, f, 48));
		CHECK("rx.one_fifo_read_reached_the_driver", ncalls == 1 && calls[0].req == OMIO_IOC_EVENT && calls[0].fd == FD_ONU_EV);
		CHECK("rx.exchange_header_is_the_vendors", ncalls >= 1 && calls[0].error == 0 && calls[0].length == 1992u);
		snap();
		CHECK("rx.counted_downstream", pg.mib_reset == 1u && pg.dir[0].action[15] == 1u && pg.dir[0].arak[2] == 1u);
		CHECK("rx.recorded", log_head() == base + 1u && last_rec(&r) && r.dir == OMIO_DIR_DOWN && r.len == 48u &&
		      !memcmp(r.msg, f, 48) && r.origin == OLOG_O_UNKNOWN + 3u);
		CHECK("counts.rx_one_request", omci_counts(&mib, &oc) && oc.down == 1u && oc.req == 1u && oc.ans == 2u);
		/* the OLT's MIB reset made the first provisioning pin beside omci.log (omcid_sys_keep.c: temp +
		 * rename, its own kind, still open, the reset under omci.log's number) */ /*@ TASKS #737 (W1157) */
		{
			static u8 kp[OLOG_KEEP_PIN_BYTES] __attribute__((aligned(8)));
			const struct olog_hdr *kh = (const struct olog_hdr *)(const void *)kp;
			struct stat kst;
			char tp[512];
			snprintf(tp, sizeof tp, "%s/omci_first.log.tmp", workdir);
			CHECK("keep.first_pin_made", get_file("omci_first.log", kp, sizeof kp) == 0 && olog_check(kp, sizeof kp) == 0 &&
			      kh->kind == OLOG_KIND_FIRST && kh->state == OLOG_END_OPEN && kh->head == log_head() && kh->tseq <= kh->head &&
			      kh->wpos > 0u &&
			      WM_REAL_STAT(tp, &kst) != 0);
		}
	}

	/*@ ---- rx_ext (TASKS #632 N2.6): an extended message longer than 48 bytes is recorded whole, flagged extended ---- */
	{
		static u8 x[60];
		memset(x, 0, sizeof x);
		x[0] = 0x00; x[1] = 0x05; x[2] = 0x40 | 9; x[3] = 0x0B; x[4] = 0x01; x[5] = 0x01;     /* Get ONU2-G, extended */
		x[8] = 0; x[9] = 50; x[10] = 0x80; x[11] = 0x00;
		for (i = 12; i < 60u; i++) x[i] = (u8)i;
		element(e, &n, x, 60);
		stage(e, n);
		base = log_head();
		rc = omci_rx_event(&ctx, &id, out, sizeof out, &olen);
		snap();
		CHECK("rx_ext.recorded_whole_with_ext", rc == 1 && log_head() == base + 1u && last_rec(&r) && r.len == 60u &&
		      (r.flags & OMIO_TRF_EXT) && !(r.flags & OMIO_TRF_TRUNC) && !memcmp(r.msg, x, 60));
		CHECK("counts.rx_extended_counted", omci_counts(&mib, &oc) && oc.down == 2u && oc.req == 2u);
	}

	/*@ ---- rx_dl (TASKS #632 step 3): a Start software download request and an AK downstream ---- */
	{
		baseline(f, 0x0006, 0x40 | 19, 7, 1, NULL, 0);    /* Start software download, AR */
		element(e, &n, f, 48);
		stage(e, n);
		rc = omci_rx_event(&ctx, &id, out, sizeof out, &olen);
		baseline(f, 0x0007, 0x20 | 9, 256, 0, NULL, 0);   /* an AK downstream: a message, not a request */
		element(e, &n, f, 48);
		stage(e, n);
		rc = omci_rx_event(&ctx, &id, out, sizeof out, &olen);
		CHECK("counts.download_start_and_an_ak", omci_counts(&mib, &oc) && oc.down == 4u && oc.req == 3u && oc.dls == 1u &&
		      oc.dle == 0u);
		staged_len = 0;
	}

	/* ---- bypass: other ids carry bytes the hook would act on; nothing changes ---- */
	{
		static struct omio_stats p1 __attribute__((aligned(8)));
		static u8 r1[OLOG_FILE_BYTES] __attribute__((aligned(8)));
		static const u8 res4[] = { 0x04 };
		static u8 x[64], el[16];
		u32 k;
		snap();
		memcpy(&p1, &pg, sizeof p1);
		memcpy(r1, lg, sizeof r1);
		/* the optic event FIFO pop: the "driver" hands it an OMCI element (counted as short if it were hooked) */
		baseline(f, 0x0002, 0x40 | 9, 256, 0, NULL, 0);
		element(e, &n, f, 48);
		stage(e, n);
		ncalls = 0;
		rc = omci_rx_optic_event(&ctx, &id, el, &olen);
		CHECK("bypass.optic_pop_reached_the_driver_once", ncalls == 1 && calls[0].req == OMCID_IOC_OPTIC_EVENT_FIFO &&
		      calls[0].length == 16u);
		/* a read of another id on the onu fd (the GTC status): an OMCI element again */
		stage(e, n);
		ncalls = 0;
		memset(x, 0, sizeof x);
		rc = dev_ctl(0, ctx.onu_fd, 0x402c0101u /* a READ id: dir 2 */, x, 44);
		CHECK("bypass.read_reached_the_driver_once", ncalls == 1 && calls[0].req == 0x402c0101u);
		/* a write of another id whose payload IS an error-answer exchange */
		baseline(f, 0x0003, 0x20 | 8, 309, 1, res4, 1);
		x[0] = 0; x[1] = 0; x[2] = 0; x[3] = 44;
		memcpy(x + 4, f, 44);
		ncalls = 0;
		rc = dev_ctl(0, ctx.onu_fd, 0x8020010bu /* a WRITE id */, x, 48);
		CHECK("bypass.write_reached_the_driver_unchanged", ncalls == 1 && calls[0].req == 0x8020010bu &&
		      calls[0].length == 48u && !memcmp(calls[0].in, x, 48) && calls[0].in[12] == 4);
		snap();
		CHECK("bypass.counters_unchanged", !memcmp(&p1, &pg, sizeof pg));
		CHECK("bypass.log_unchanged", have_log && !memcmp(r1, lg, sizeof lg));
		/* every id through dev_ctl except the two: a sweep of reads and writes, none counted */
		for (k = 0; k < 4; k++) {
			static const u32 ids[] = { 0xc0540501u, 0x40200402u, 0x800402c9u, 0x87c00425u };
			stage(e, n);
			memcpy(x + 4, f, 44);
			(void)dev_ctl(0, ctx.onu_fd, ids[k], x, 48);
		}
		snap();
		CHECK("bypass.sweep_counters_unchanged", !memcmp(&p1, &pg, sizeof pg));
		CHECK("counts.bypass_counts_nothing", omci_counts(&mib, &oc) && oc.down == 4u && oc.req == 3u && oc.ans == 2u &&
		      oc.fail == 1u);
		CHECK("bypass.sweep_log_unchanged", have_log && !memcmp(r1, lg, sizeof lg));
		staged_len = 0;
	}

	/* ---- order: one driver call per hooked ioctl, and the empty FIFO stays "nothing" ---- */
	{
		ncalls = 0;
		rc = omci_rx_event(&ctx, &id, out, sizeof out, &olen);
		CHECK("order.empty_fifo_is_nothing", rc == 0 && ncalls == 1 && calls[0].req == OMIO_IOC_EVENT);
	}

	/*@ ---- page (TASKS #632 step 3): the stats page's counting ---- */
	pg_test_stats_layout();
	pg_test_stats_count();
	pg_test_stats_ring();
	pg_test_counters_restore();
	pg_test_seed_restart();
	pg_test_counters_clock();

	dprintf(1, "hook_test: %d checks, %d failed\n", checks, fails);
	if (!checks) {
		dprintf(1, "hook_test: BROKEN PROBE: nothing checked\n");
		return 2;
	}
	return fails ? 1 : 0;
}

WM_WRAP_IOCTL(fake_ioctl)
WM_WRAP_OPEN(fake_open)
WM_WRAP_RENAME(fake_rename)
WM_WRAP_UNLINK(fake_unlink)
WM_WRAP_MKDIR(fake_mkdir)
WM_WRAP_STAT(fake_stat)
