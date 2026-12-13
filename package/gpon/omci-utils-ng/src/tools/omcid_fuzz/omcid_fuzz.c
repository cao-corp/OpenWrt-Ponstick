/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_fuzz.c — TASKS #375: a structure-aware fuzzer of OUR omcid's PURE tier (codec, MIB, dispatcher, every handler
 * group, the MCC packet path, the driver-event and timer entry points), built for the HOST with ASan + UBSan.
 *
 * WHAT IT DRIVES (each the daemon's own entry point, src/omcid/omcid_main.c, read-only):
 *   setup   = the daemon's order: run defaults, -o 160 -i 0 -g1, the group hooks (equipment / misc env read / table clock /
 *             notify / PM notify / software image /proc/mtd / UNI host / MCC io), omcid_swimage_boot_read, omci_api_init_seq,
 *             mib_init_ex (the MIB TEMPLATE through omcid_mibfile_load = the pure loader), omci_api_start, omci_mcc_init;
 *   steps   = msg_handle (OMCI requests), omci_mcc_rx (exception frames from the LAN), omcid_alarm_onu_event /
 *             omcid_pm_interval_end_event / omcid_alarm_optic_event (driver events), and the loop's timers (alarm / PM
 *             tick, mib_copy_expire, the deferred Test results, omci_mcc_tick) on a fake monotonic clock.
 *   driver  = ctx->dev_issue / dev_issue_optic / dev_issue_fd -> a FAKE driver: plausible answers (the harness's stock
 *             fixtures: capability, port map, LAN port 0; a stateful GEM-port / table-row / meter store), and per episode a
 *             GARBLE rate at which a call fails (-1 / -5 / random) or answers random / half-filled bytes.
 *
 * GENERATION (deterministic from --seed): per step a request built from OUR registry (every registered class, its
 * attribute sizes, writable bits, set-by-create mask, the instances present in the MIB): every message type 4..29 plus
 * the invalid ones, baseline and extended, masks inside and beyond the attribute count, values at / around each
 * attribute's size, pointers drawn from live instance ids, shell metacharacters in strings; a share of mutated and of
 * pure random frames; MCC frames (IGMP v2/v3, MLD v1/v2, structure-aware then mutated); driver events; clock jumps.
 * STORM episodes: Create every instance a class accepts until the pool refuses, Delete them all, three cycles — the MIB
 * node count and the fake driver's live objects must come back (an unbounded or leaking pool shows as growth).
 *
 * ISOLATION: one fork()ed child per EPISODE (fresh process state: every group's file-static starts as at daemon start).
 * The child writes each step to the episode log BEFORE running it (write-ahead), so a crash, a sanitizer abort or a
 * hang leaves the exact input sequence behind; a per-step itimer (--step-budget-ms) turns a hang into SIGALRM.
 * FATAL findings (stop the run, save + shrink the reproducer): a sanitizer report, a signal, a step over budget.
 * SOFT findings (reported, the run continues; the first of each name saved): the invariants below.
 *
 * INVARIANTS checked after every step (each a named soft finding):
 *   rsp-*        a reply is a well-formed frame: parses, echoes TCI/class/instance, MT = action|AK, baseline 48 B /
 *                extended 10+len+4 B, fits the buffer;
 *   lock-depth   the MIB lock depth is 0 between steps;
 *   mib-walk     every class list is sorted, every node used, the walk count == me_count == used pool nodes;
 *   create-fail-leaves-me / create-ok-no-me / delete-ok-me-remains   the ME exists exactly as the reply says;
 *   notify-*     every autonomous frame (alarm / AVC / TCA / Test result) parses and carries a correct MIC;
 *   net-shape    a netifd request for the OLT's IP host (ME 134 / 347, OMCID-FIX(ip host via netifd), TASKS #675 — W1029
 *                re-aimed it from the UCI write #675 removed) to another interface than omci_host / omci_host6, without
 *                "device" "@host" first, with an option or a proto that interface does not take, an option twice, a
 *                wrong value count, or a missing / over-long value (the OLT controls the values);
 *   estop-state  the O7 latch's write (estop_set) with a state other than 0 / 1 — what config_onu boot hands gtccs (W960:
 *                until TASKS #632 (b) this was env-protected, an env_set on nPassword / nSerial / goi_config / ethaddr; omcid
 *                has no U-Boot env writer since then, so that one is impossible by construction);
 *   reset-size-drift  the MIB size right after a rebuilding MIB reset differs from the episode's first one;
 *   storm-me-leak / storm-drv-leak   a Create/Delete cycle does not return the MIB node count / the driver's objects.
 *
 * Usage (from omci-utils-ng/, the template paths are relative to it):
 *   omcid_fuzz [--seed N] [--iters N | --seconds T] [--episode-len N] [--template P[,P...]] [--out DIR]
 *              [--step-budget-ms MS] [--garble PCT] [--storm-every N] [--iphost PCT] [--no-shrink] [--quiet]
 *              (--iphost PCT: that share of the steps Sets ME 134 / 347 — the netifd path; default 0)
 *   omcid_fuzz --replay FILE [--out DIR]          re-run one saved episode (rc as below)
 *   omcid_fuzz --selftest asan|hang|leak|soft|netshape   POSITIVE CONTROLS: a planted defect each detector must catch (rc 1)
 * EXIT: 0 no finding; 1 a FATAL finding (reproducer saved) or, with --strict-soft, a soft one; 2 BROKEN PROBE (bad
 * arguments, a template that does not load, the daemon's init failing, or a run that answered no request).
 * LIMITATIONS: tools/omcid_fuzz/README.md and TOOLS.md.
 */
#define _GNU_SOURCE
#include "omcid.h"
#include "omcid_equip.h"
#include "omcid_qos.h"
#include "omcid_uni.h"
#include "omcid_swimage.h"
#include "omcid_misc.h"
#include "omcid_mcast.h"
#include "omcid_mcc.h"
#include "omcid_alarm.h"
#include "omcid_pm.h"
#include "omcid_table.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <dirent.h>
#include <ctype.h>
#include "crc32/crc32.h"

/* ------------------------------------------------------------------------------------------ sanitizer options */
const char *__asan_default_options(void);
const char *__asan_default_options(void) { return "detect_leaks=0:handle_abort=1:abort_on_error=0:exitcode=86"; }
const char *__ubsan_default_options(void);
const char *__ubsan_default_options(void) { return "print_stacktrace=1:halt_on_error=1:exitcode=87"; }

#define EXIT_SOFT 3            /* the child: only used by --selftest soft / --strict-soft to report a soft finding */
#define MAX_REC   20000u       /* records per episode */
#define REC_MAX_BYTES 4200u    /* the longest record payload (a 2000-byte frame in hex + the header) */

/* ===================================================================================== the deterministic PRNG */
static u64 g_rng;
static u64 rnd64(void)
{
	u64 z = (g_rng += 0x9e3779b97f4a7c15ull);
	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
	z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
	return z ^ (z >> 31);
}
static u32 rnd(u32 n) { return n ? (u32)(rnd64() % n) : 0; }
static bool chance(u32 pct) { return rnd(100) < pct; }

/* the fake driver's own stream (so a replay, which does not generate, consumes the same driver randomness) */
static u64 g_drng;
static u32 drnd(u32 n)
{
	u64 z = (g_drng += 0x9e3779b97f4a7c15ull);
	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
	z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
	z ^= z >> 31;
	return n ? (u32)(z % n) : 0;
}

/* ================================================================================ shared statistics (mmap) */
#define NSOFT 32
struct stats {
	u64 episodes, steps, omci, replies, dropped, mcc, mcc_sent, events, ticks, notify, tests_run;
	u64 net_set[2], net_remove[2];  /* netifd requests per interface (omci_host = ME 134, omci_host6 = ME 347) */
	u64 by_action[32], by_result[16];
	u64 ioctls, garbled;
	u32 max_me, max_copy;
	u16 cls_seen_max[65536];      /* max live instances per class over the run */
	u8  cls_ok[65536 / 8];        /* classes that answered something other than 4 (unknown ME) */
	u32 triples;                  /* distinct (class, action, result) seen */
	u8  triple_bits[1u << 20];    /* hash set (class*32+action)*16+result, 2^23 bits */
	char soft_name[NSOFT][40];
	u64 soft_count[NSOFT];
	char soft_repro[NSOFT][720];
	u32 nsoft;
	/* storms */
	u32 storm_runs, storm_cap_hits;
	u32 storm_pool_peak;
	char storm_note[256][160];
	u32 storm_note_n[256];
	u32 nstorm_note;
	/* the MIB size right after each rebuild (reset-size-drift) */
	u32 reset_rebuilds;
	/* growth curve (MIB nodes after each MIB reset across the run, first 64) */
	u32 reset_sizes[64];
	u32 nreset_sizes;
};
static struct stats *S;

static void storm_note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void storm_note(const char *fmt, ...)
{
	char b[160];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	for (u32 i = 0; i < S->nstorm_note; i++)
		if (!strcmp(S->storm_note[i], b)) { S->storm_note_n[i]++; return; }
	if (S->nstorm_note < 256) {
		memcpy(S->storm_note[S->nstorm_note], b, sizeof b);
		S->storm_note_n[S->nstorm_note++] = 1;
	}
}

/* ===================================================================================== the episode log */
static int g_log = -1;               /* write-ahead episode log (child) */
static char g_log_path[512];
static char g_out[400] = "build/scratch/omcid_fuzz";
static u32 g_step;                    /* the step being executed (1-based) */
static bool g_replaying;
static u32 g_ep;
static u64 g_seed;
static const char *g_tmpl_path;
static u32 g_garble;                  /* percent of driver calls garbled in this episode */
static bool g_garble_on;              /* only after the daemon's init: an init that fails ends the daemon (not a finding) */
static const char *g_selftest = "";
static u32 g_iphost_pct;           /* --iphost PCT: the share of steps that Set ME 134 / 347 (gen_iphost) */
static u32 g_budget_ms = 3000;
static bool g_quiet;
static bool g_trace;
static u32 g_mcc_pct = 10;            /* --mcc-pct: the share of steps that are exception (IGMP / MLD) frames */                  /* OMCID_FUZZ_TRACE=1: every OMCI request/reply and GEM/meter driver call to stderr */

static void hexput(char *o, const u8 *b, u32 n)
{
	static const char hx[] = "0123456789abcdef";
	for (u32 i = 0; i < n; i++) {
		o[2 * i] = hx[b[i] >> 4];
		o[2 * i + 1] = hx[b[i] & 15];
	}
	o[2 * n] = 0;
}

static void log_line(const char *s)
{
	size_t n = strlen(s), off = 0;
	if (g_log < 0)
		return;
	while (off < n) {
		ssize_t w = write(g_log, s + off, n - off);
		if (w <= 0)
			break;
		off += (size_t)w;
	}
}

static void log_rec(char kind, u32 arg, const u8 *b, u32 n)
{
	static char line[REC_MAX_BYTES + 64];
	int k = snprintf(line, sizeof line, "%c %u ", kind, arg);
	if (n > 2048)
		n = 2048;
	hexput(line + k, b, n);
	strcat(line, "\n");
	log_line(line);
}

/* ===================================================================================== soft findings */
static void soft(const char *name, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void soft(const char *name, const char *fmt, ...)
{
	char msg[300];
	va_list ap;
	u32 i;
	va_start(ap, fmt);
	vsnprintf(msg, sizeof msg, fmt, ap);
	va_end(ap);
	for (i = 0; i < S->nsoft; i++)
		if (!strcmp(S->soft_name[i], name))
			break;
	if (i == S->nsoft && S->nsoft < NSOFT) {
		snprintf(S->soft_name[i], sizeof S->soft_name[i], "%s", name);
		S->nsoft++;
	}
	if (i >= NSOFT)
		return;
	S->soft_count[i]++;
	fprintf(stderr, "SOFT %s step %u: %s\n", name, g_step, msg);
	if (S->soft_count[i] <= 20 && !g_replaying) {
		char lp[600], line[700];
		int fd;
		snprintf(lp, sizeof lp, "%s/soft.log", g_out);
		snprintf(line, sizeof line, "seed %llu ep %u step %u %s: %s\n", (unsigned long long)g_seed, g_ep, g_step, name, msg);
		fd = open(lp, O_WRONLY | O_CREAT | O_APPEND, 0644);
		if (fd >= 0) { if (write(fd, line, strlen(line)) < 0) {} close(fd); }
	}
	if (S->soft_count[i] == 1 && !g_replaying) {
		/* the first occurrence of this invariant: keep the episode log so far as its reproducer */
		char dst[600], buf[65536];
		int in, outf;
		ssize_t r;
		snprintf(dst, sizeof dst, "%s/soft-%s-seed%llu-ep%u.txt", g_out, name, (unsigned long long)g_seed, g_ep);
		snprintf(S->soft_repro[i], sizeof S->soft_repro[i], "%s (step %u: %.80s)", dst, g_step, msg);
		in = open(g_log_path, O_RDONLY);
		outf = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (in >= 0 && outf >= 0)
			while ((r = read(in, buf, sizeof buf)) > 0)
				if (write(outf, buf, (size_t)r) != r)
					break;
		if (in >= 0) close(in);
		if (outf >= 0) close(outf);
	}
}

/* ===================================================================================== the fake driver */
struct gem { u32 id, gpix; bool used; };
struct row { u32 id, idx; u32 data[8]; bool used; };
static struct {
	struct gem gem[256];
	struct row rows[1024];
	u8 meter[256];
	u32 tcont_live;
	u64 calls;
	bool planted_asan;
} D;

static u32 drv_live_gem(void) { u32 n = 0; for (u32 i = 0; i < 256; i++) n += D.gem[i].used; return n; }
static u32 drv_live_meter(void) { u32 n = 0; for (u32 i = 0; i < 256; i++) n += D.meter[i]; return n; }

static struct row *row_find(u32 id, u32 idx, bool create)
{
	for (u32 i = 0; i < 1024; i++)
		if (D.rows[i].used && D.rows[i].id == id && D.rows[i].idx == idx)
			return &D.rows[i];
	if (!create)
		return NULL;
	for (u32 i = 0; i < 1024; i++)
		if (!D.rows[i].used) {
			memset(&D.rows[i], 0, sizeof D.rows[i]);
			D.rows[i].used = true;
			D.rows[i].id = id;
			D.rows[i].idx = idx;
			return &D.rows[i];
		}
	return NULL;
}

static int drv(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	bool rd = ((cmd >> 29) & 2u) != 0;
	u32 *w = (u32 *)data;
	u8 *b = (u8 *)data;
	u32 in0 = (data && size >= 4) ? w[0] : 0;
	(void)ctx;
	D.calls++;
	S->ioctls++;
	if (g_trace && (cmd == OMCID_IOC_GPE_GEM_PORT_ADD || cmd == OMCID_IOC_GPE_GEM_PORT_DELETE ||
			cmd == OMCID_IOC_GPE_METER_CREATE || cmd == OMCID_IOC_GPE_METER_DELETE || cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET))
		fprintf(stderr, "   drv 0x%08x in0 %u%s\n", cmd, in0,
			cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET && data ? "" : "");
	if (g_garble && g_garble_on && drnd(100) < g_garble) {
		S->garbled++;
		switch (drnd(5)) {
		case 0: return -1;
		case 1: return -5;
		case 2: return -(int)(1 + drnd(5000));
		case 3:
			if (data && size && rd)
				for (u32 i = 0; i < size; i++) b[i] = (u8)drnd(256);
			return 0;
		default:
			if (data && size && rd) {
				memset(data, 0, size);
				for (u32 i = 0; i < size / 2; i++) b[i] = (u8)drnd(256);
			}
			return 0;
		}
	}
	if (!data || !size)
		return 0;
	if (rd) {
		/* stock fixtures (omcid_exec_diff IOR_FIXTURES), then the stateful stores */
		bool keep_in = cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET || cmd == OMCID_IOC_GPE_GEM_PORT_GET ||
			       cmd == OMCID_IOC_GPE_GEM_PORT_ADD;
		if (!keep_in)
			memset(data, 0, size);
		if (cmd == OMCID_IOC_GPE_CAPABILITY_GET && size >= 28) {
			w[0] = 256; w[1] = 256; w[2] = 1; w[3] = 0; w[4] = 88; w[5] = 2594; w[6] = 4;
		} else if (cmd == OMCID_IOC_ONU_PORTMAP_GET && size >= 12) {
			b[0] = 4;
			for (u8 i = 0; i < 4; i++) b[1 + i] = i;
		} else if (cmd == OMCID_IOC_LAN_PORT_CFG_GET && in0 == 0 && size >= sizeof(struct lan_port_cfg_751)) {
			struct lan_port_cfg_751 *l = (struct lan_port_cfg_751 *)data;
			l->index = 0; l->uni_port_en = 1; l->mdio_dev_addr = -1; l->gmux_mode = 4; l->mode = 15;
			l->duplex_mode = 1; l->flow_control_mode = 4; l->speed_mode = 5; l->max_frame_size = 2000;
			l->lpi_enable = 1; l->autoneg_mode = 3;
		} else if (cmd == OMCID_IOC_GPE_METER_CREATE) {
			u32 i;
			for (i = 0; i < 256 && D.meter[i]; i++)
				;
			if (i == 256)
				return -1;
			D.meter[i] = 1;
			w[0] = i;
		} else if (cmd == OMCID_IOC_GPE_GEM_PORT_ADD && size >= sizeof(struct gpe_gem_port)) {
			struct gpe_gem_port *g = (struct gpe_gem_port *)data;
			u32 i, fr = 256;
			for (i = 0; i < 256; i++) {
				if (D.gem[i].used && D.gem[i].id == g->gem_port_id)
					return -1;                     /* already defined */
				if (!D.gem[i].used && fr == 256)
					fr = i;
			}
			if (fr == 256)
				return -1;
			D.gem[fr].used = true;
			D.gem[fr].id = g->gem_port_id;
			D.gem[fr].gpix = fr;
			g->gem_port_index = fr;
		} else if (cmd == OMCID_IOC_GPE_GEM_PORT_GET && size >= sizeof(struct gpe_gem_port)) {
			struct gpe_gem_port *g = (struct gpe_gem_port *)data;
			u32 i;
			for (i = 0; i < 256; i++)
				if (D.gem[i].used && D.gem[i].id == g->gem_port_id)
					break;
			if (i == 256)
				return -1;
			g->gem_port_index = D.gem[i].gpix;
		} else if (cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET && size >= 48) {
			struct gpe_table_entry *t = (struct gpe_table_entry *)data;
			struct row *r = row_find(t->id, t->index, false);
			if (r)
				memcpy(t->data, r->data, sizeof t->data);
			else
				memset(t->data, 0, sizeof t->data);
		} else if (cmd == OMCID_IOC_GPE_METER_CFG_GET && size >= 28) {
			for (u32 i = 1; i < 7; i++) w[i] = 0x100 + i;
		}
		return 0;
	}
	if (cmd == OMCID_IOC_GPE_GEM_PORT_DELETE && size >= 4) {
		for (u32 i = 0; i < 256; i++)
			if (D.gem[i].used && D.gem[i].id == in0) {
				D.gem[i].used = false;
				return 0;
			}
		return -1;
	}
	if (cmd == OMCID_IOC_GPE_METER_DELETE && size >= 4) {
		if (in0 < 256 && D.meter[in0]) {
			D.meter[in0] = 0;
			return 0;
		}
		return -1;
	}
	if (cmd == OMCID_IOC_GPE_TABLE_ENTRY_SET && size >= 48) {
		struct gpe_table_entry *t = (struct gpe_table_entry *)data;
		struct row *r = row_find(t->id, t->index, true);
		if (r)
			memcpy(r->data, t->data, sizeof r->data);
	}
	(void)fd;
	return 0;
}
static int drv_onu(struct omci_ctx *ctx, u32 cmd, void *data, u32 size) { return drv(ctx, OMCID_FD_ONU, cmd, data, size); }
static int drv_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size) { return drv(ctx, OMCID_FD_OPTIC, cmd, data, size); }

/* ===================================================================================== the daemon's hooks, faked */
static u64 g_now_ms = 1000000;       /* the fake monotonic clock */
static u64 now_ms(void) { return g_now_ms; }
static u64 hk_clock_us(void *u) { (void)u; return g_now_ms * 1000u; }

static int hk_sfp(void *u, u32 dev, u32 cmd, void *payload, u32 size)
{
	(void)u; (void)cmd;
	if (dev >= 2u)
		return -1;
	if (payload && size)
		memset(payload, 0, size);       /* an EEPROM of zeros: the inits keep their template values */
	return 0;
}

static const char *const ENV[][2] = {
	{ "image0_is_valid", "1" }, { "image1_is_valid", "1" }, { "committed_image", "0" },
	{ "image0_version", "V8R017C00S201" }, { "image1_version", "6BA1896SPE2C05" }, { "olt_type", "0" },
};
static int hk_env_get(void *u, const char *name, char *buf, u32 cap)
{
	(void)u;
	for (u32 i = 0; i < sizeof ENV / sizeof ENV[0]; i++)
		if (!strcmp(name, ENV[i][0])) {
			for (u32 k = 0; k < cap; k++)
				buf[k] = k < strlen(ENV[i][1]) ? ENV[i][1][k] : 0;
			return 0;
		}
	return OMCID_ENV_ABSENT;
}
/*@ TASKS #632 (b) (W949): the O7 latch is omcid's own file, not the env (OMCID-FIX(o7 latch not in the env)) — the hook the
 * daemon writes it through; the value is what config_onu boot hands the driver (gtccs), so only 0 and 1 are meaningful */
static int hk_estop_set(void *u, u8 state)
{
	(void)u;
	if (state > 1u)
		soft("estop-state", "estop_set(%u)", state);
	return 0;
}
static struct { bool used; u64 due; u16 cls, inst, tci; u8 dev; } g_tests[8];
static int hk_test_defer(void *u, u32 delay_ms, u16 cls, u16 inst, u16 tci, u8 dev)
{
	(void)u;
	for (u32 i = 0; i < 8; i++)
		if (!g_tests[i].used) {
			g_tests[i].used = true;
			g_tests[i].due = g_now_ms + delay_ms;
			g_tests[i].cls = cls; g_tests[i].inst = inst; g_tests[i].tci = tci; g_tests[i].dev = dev;
			return 0;
		}
	return -1;
}
static int hk_reboot(void *u, u32 delay_ms) { (void)u; (void)delay_ms; return 0; }
static int misc_env_get(const char *name, char *out, u32 len) { return hk_env_get(NULL, name, out, len); }

static void check_notify(const u8 *frame, u32 len, const char *what)
{
	struct omci_msg m;
	S->notify++;
	if (!frame || len < OMCI_HDR_LEN || len > OMCI_FRAME_MAX) {
		soft("notify-len", "%s frame length %u", what, len);
		return;
	}
	if (omci_parse(frame, len, &m) != 0) {
		soft("notify-parse", "%s frame does not parse (len %u, dev 0x%02x)", what, len, frame[3]);
		return;
	}
	if (m.mic_bad)
		soft("notify-mic", "%s frame class %u inst 0x%x action %u: MIC wrong", what, m.class_id, m.instance, m.action);
	if (!m.extended && len != OMCI_BASELINE_LEN)
		soft("notify-len", "%s baseline frame of %u bytes", what, len);
}
static int hk_notify(struct omci_ctx *ctx, const u8 *frame, u32 len) { (void)ctx; check_notify(frame, len, "notification"); return 0; }
static int hk_pm_notify(struct omci_ctx *ctx, const u8 *frame, u32 len, void *u) { (void)ctx; (void)u; check_notify(frame, len, "PM TCA"); return 0; }

static long hk_proc_mtd(void *u, char *buf, u32 cap)
{
	static const char t[] = "dev:    size   erasesize  name\nmtd0: 00040000 00010000 \"uboot\"\nmtd1: 00080000 00010000 "
		"\"uboot_env\"\nmtd2: 00740000 00010000 \"linux\"\nmtd3: 001e0000 00010000 \"kernel\"\nmtd4: 00560000 00010000 "
		"\"rootfs\"\nmtd5: 00080000 00010000 \"rootfs_data\"\nmtd6: 00800000 00010000 \"image1\"\n";
	(void)u;
	if (cap <= sizeof t - 1)
		return -1;
	memcpy(buf, t, sizeof t);
	return (long)(sizeof t - 1);
}

/*@ one netifd request of the OLT's IP host (TASKS #675, OMCID-FIX(ip host via netifd): `network add_dynamic` / the interface's
 * `remove`, omcid_net_ops.h): the SHAPE omcid_me_uni.c's builders hand the daemon's ubus glue — interface omci_host (ME 134
 * instance 0) or omci_host6 (ME 347); "device" "@host" first; each option a key of omcid_net_ops.h's table, ridden under
 * a proto the table lists for it (r684 IH3: the table is the one place an option's name, netifd type and protos are known)
 * and at most once; the interface's proto one it takes (134: dhcp | static; 347: static | dhcpv6); STR = one value, LIST =
 * 1..2; every value present and short (the longest legitimate one: ME 134's client id as hex, 00 + 25 bytes = 52 characters) */
static int net_idx(const char *name)
{
	return !name ? -1 : !strcmp(name, OMCID_NET_IPHOST) ? 0 : !strcmp(name, OMCID_NET_IPHOST6) ? 1 : -1;
}
static int hk_net_set(void *u, const char *name, const struct omcid_net_opt *o, u32 n)
{
	static const char *const protos[2][2] = { { "dhcp", "static" }, { "static", "dhcpv6" } };
	int w = net_idx(name);
	u32 seen = 0;
	const char *proto = NULL;
	(void)u;
	if (w < 0 || !o || n < 2 || n > 8) {
		soft("net-shape", "add_dynamic %s with %u options", name ? name : "?", n);
		return 0;
	}
	S->net_set[w]++;
	if (o[0].key != OMCID_NK_DEVICE || o[0].n != 1 || !o[0].v[0] || strcmp(o[0].v[0], OMCID_NET_DEVICE))
		soft("net-shape", "%s: the first option is not device %s", name, OMCID_NET_DEVICE);
	for (u32 i = 0; i < n; i++)
		if (o[i].key == OMCID_NK_PROTO && o[i].n == 1 && o[i].v[0])
			proto = o[i].v[0];
	for (u32 i = 0; i < n; i++) {
		const struct omcid_net_keydef *d = o[i].key < OMCID_NK_N ? &omcid_net_keys[o[i].key] : NULL;
		const char *nm = d ? d->name : "?";
		if (!d || (seen & (1u << o[i].key))) {
			soft("net-shape", "%s: option %s %s", name, nm, !d ? "not in the table" : "twice");
			continue;
		}
		seen |= 1u << o[i].key;
		if (proto && strcmp(d->protos, "*")) {
			const char *p = strstr(d->protos, proto);
			size_t l = strlen(proto);
			if (!p || (p != d->protos && p[-1] != ' ') || (p[l] && p[l] != ' '))
				soft("net-shape", "%s: option %s under proto %s (it rides %s)", name, nm, proto, d->protos);
		}
		if (d->kind == OMCID_NET_STR ? o[i].n != 1 : (o[i].n < 1 || o[i].n > 2))
			soft("net-shape", "%s: option %s kind %u with %u values", name, nm, d->kind, o[i].n);
		for (u32 v = 0; v < o[i].n && v < 2u; v++)
			if (!o[i].v[v] || strnlen(o[i].v[v], 64) > 52)
				soft("net-shape", "%s: option %s value %u missing or longer than 52", name, nm, v);
	}
	if (!proto)
		soft("net-shape", "%s: no proto", name);
	else if (strcmp(proto, protos[w][0]) && strcmp(proto, protos[w][1]))
		soft("net-shape", "%s: proto %s", name, proto);
	return 0;
}
static int hk_net_remove(void *u, const char *name)
{
	int w = net_idx(name);
	(void)u;
	if (w < 0)
		soft("net-shape", "remove of interface %s", name ? name : "?");
	else
		S->net_remove[w]++;
	return 0;
}
static long hk_uci_get(void *u, const char *path, char *out, u32 cap)
{
	(void)u; (void)path;
	if (cap < 8)
		return -1;
	strcpy(out, "static");
	return 6;
}
static int hk_hwaddr(void *u, const char *ifn, u8 mac[6])
{
	static const u8 m[6] = { 0xac, 0x9a, 0x96, 0, 2, 0 };
	(void)u; (void)ifn;
	memcpy(mac, m, 6);
	return 0;
}
static int hk_addr4(void *u, const char *ifn, int nm, u8 out[4])
{
	(void)u; (void)ifn;
	out[0] = nm ? 255 : 192; out[1] = nm ? 255 : 168; out[2] = nm ? 255 : 1; out[3] = nm ? 0 : 10;
	return 0;
}
static int hk_ll6(void *u, const char *ifn, u8 out[16])
{
	(void)u; (void)ifn;
	memset(out, 0, 16);
	out[0] = 0xfe; out[1] = 0x80; out[15] = 1;
	return 0;
}
static long hk_read_file(void *u, const char *path, char *buf, u32 cap)
{
	static const char rt[] = "Iface\tDestination\tGateway\tFlags\nhost\t00000000\t0101A8C0\t0003\n";
	static const char rs[] = "nameserver 192.168.1.1\n";
	const char *t = strstr(path, "route") ? rt : rs;
	(void)u;
	if (cap <= strlen(t))
		return -1;
	strcpy(buf, t);
	return (long)strlen(t);
}
static int mcc_send(void *u, const u8 *f, u32 len) { (void)u; (void)f; (void)len; S->mcc_sent++; return 0; }
static u64 mcc_now(void *u) { (void)u; return g_now_ms; }

/* ===================================================================================== the ctx + MIB (static: no heap) */
static struct mib g_mib;
static struct omci_ctx g_ctx;
static char g_tmpl[65536];
static long g_tmpl_len;
static struct omcid_mibfile_res g_tres;
static int tmpl_load(struct omci_ctx *ctx, struct mib *mib)
{
	return omcid_mibfile_load(ctx, mib, g_tmpl, (u32)g_tmpl_len, &g_tres);
}

static int setup(const char *tmpl_path)
{
	int fd, rc;
	static const struct omcid_equip_hooks eh = {
		.sfp_ioctl = hk_sfp, .env_get = hk_env_get, .estop_set = hk_estop_set, .clock_us = hk_clock_us,
		.test_defer = hk_test_defer, .reboot = hk_reboot, .uni_lock = omci_api_pptp_ethernet_uni_disabled };
	static const struct omcid_swimage_hooks swh = { .proc_mtd = hk_proc_mtd };
	static const struct omcid_uni_host uh = { .uci_get = hk_uci_get, .net_set = hk_net_set, .net_remove = hk_net_remove,
						  .if_hwaddr = hk_hwaddr, .if_addr4 = hk_addr4, .if_ll6 = hk_ll6,
						  .read_file = hk_read_file };
	struct omci_mcc_io io = { NULL, mcc_send, mcc_now };

	fd = open(tmpl_path, O_RDONLY);
	if (fd < 0) {
		fprintf(stderr, "omcid_fuzz: BROKEN PROBE: template %s: %s\n", tmpl_path, strerror(errno));
		return -2;
	}
	g_tmpl_len = read(fd, g_tmpl, sizeof g_tmpl - 1);
	close(fd);
	if (g_tmpl_len <= 0)
		return -2;
	memset(&g_ctx, 0, sizeof g_ctx);
	g_ctx.onu_fd = g_ctx.onu_fd_nfc = g_ctx.optic_fd = g_ctx.optic_fd_nfc = -1;
	g_ctx.mib = &g_mib;
	g_ctx.dev_issue = drv_onu;
	g_ctx.dev_issue_optic = drv_optic;
	g_ctx.dev_issue_fd = drv;
	omcid_run_defaults(&g_ctx);
	omcid_omcc_set(&g_ctx, 160);          /* -o 160 (omcid.sh's default) */
	g_ctx.iop_mask = 0;
	g_ctx.run.lct_port = 1;               /* -g1: our image's lct0 */
	g_ctx.run.tmpl_load = tmpl_load;
	g_ctx.run.tmpl_path = tmpl_path;
	g_ctx.run.hook = NULL;
	g_ctx.run.now_ms = now_ms;
	omcid_equip_hooks_set(&eh);
	omcid_misc_set_uboot_get(misc_env_get);
	omci_tbl_clock_set(now_ms);
	omcid_notify_hook_set(hk_notify);
	omcid_pm_set_notify(hk_pm_notify, NULL, false);
	omcid_swimage_hooks_set(&swh);
	omcid_uni_host_set(&uh);
	if (omcid_swimage_boot_read() < 0) {
		fprintf(stderr, "omcid_fuzz: BROKEN PROBE: omcid_swimage_boot_read failed\n");
		return -2;
	}
	rc = omci_api_init_seq(&g_ctx);
	if (rc == 0)
		rc = mib_init_ex(&g_ctx, &g_mib);
	if (rc == 0)
		rc = omci_api_start(&g_ctx);
	if (rc == 0)
		rc = omci_mcc_init(&g_ctx, &io);
	if (rc != 0) {
		fprintf(stderr, "omcid_fuzz: BROKEN PROBE: the daemon's init failed rc %d (template %s: %s, line %u)\n", rc,
			tmpl_path, g_tres.msg, g_tres.err_line);
		return -2;
	}
	omcid_notify_enable(true);
	g_garble_on = true;
	return 0;
}

/* ===================================================================================== MIB views */
/* the MIB's nodes past its static pool[] live in omcid_pool chunks (mib_node_at), so every view walks node indices
 * through the MIB's own accessor; FZ_INST_CAP bounds a view's copy (the pool fill reaches OMCID_MIB_POOL + 8 of one class) */ /*@ W874 */
#define FZ_INST_CAP (2u * OMCID_MIB_POOL)
static struct mib_node *fz_node(int i)
{
	return mib_node_at(&g_mib, (u32)i);
}

static u32 mib_instances(u16 cls, u16 *out, u32 cap)
{
	u32 n = 0;
	for (u32 c = 0; c < g_mib.nclass; c++) {
		if (g_mib.classes[c].class_id != cls)
			continue;
		for (int i = g_mib.classes[c].head; i >= 0 && n < cap; i = fz_node(i)->next)
			out[n++] = fz_node(i)->me.instance;
	}
	return n;
}

static u32 mib_class_count(u16 cls)
{
	u16 tmp[FZ_INST_CAP];
	return mib_instances(cls, tmp, FZ_INST_CAP);
}

static void check_mib(void)
{
	u32 walk = 0, used = 0;
	if (g_mib.lock.depth != 0)
		soft("lock-depth", "MIB lock depth %d between steps", g_mib.lock.depth);
	for (u32 c = 0; c < g_mib.nclass; c++) {
		int prev = -1;
		u32 n = 0;
		for (int i = g_mib.classes[c].head; i >= 0; i = fz_node(i)->next) {
			if (i >= (int)mib_node_cap(&g_mib) || ++n > mib_node_cap(&g_mib)) {
				soft("mib-walk", "class %u: list index %d / length runs past the pool", g_mib.classes[c].class_id, i);
				return;
			}
			if (!fz_node(i)->used || fz_node(i)->me.class_id != g_mib.classes[c].class_id)
				soft("mib-walk", "class %u: node %d used %d class %u", g_mib.classes[c].class_id, i,
				     fz_node(i)->used, fz_node(i)->me.class_id);
			if ((int)fz_node(i)->me.instance <= prev)
				soft("mib-walk", "class %u: instances not strictly sorted (0x%x after 0x%x)", g_mib.classes[c].class_id,
				     fz_node(i)->me.instance, prev);
			prev = fz_node(i)->me.instance;
		}
		walk += n;
		if (n > S->cls_seen_max[g_mib.classes[c].class_id])
			S->cls_seen_max[g_mib.classes[c].class_id] = (u16)n;
	}
	for (u32 i = 0; i < mib_node_cap(&g_mib); i++)
		used += mib_node_at(&g_mib, i)->used;
	if (walk != g_mib.me_count || used != g_mib.me_count)
		soft("mib-walk", "walk %u, used nodes %u, me_count %u", walk, used, g_mib.me_count);
	if (g_mib.me_count > S->max_me)
		S->max_me = g_mib.me_count;
	if (g_mib.copy_num > S->max_copy)
		S->max_copy = g_mib.copy_num;
	if (g_mib.copy_num > OMCID_MIB_COPY_MAX)
		soft("mib-walk", "copy_num %u > %u", g_mib.copy_num, OMCID_MIB_COPY_MAX);
}

/* ===================================================================================== executing a record */
static u32 g_first_reset_size;        /* the MIB size after the episode's first rebuilding MIB reset */
static u32 g_storm_me0, g_storm_gem0, g_storm_meter0, g_storm_rows0;
static u32 g_storm_rowkeys[1024][2], g_storm_nrowkeys;     /* the non-zero (table id, index) rows at the checkpoint */
static int g_storm_class = -1;
static u32 g_storm_peak;

/* GPE table rows holding a non-zero data word (a row written back to zeros counts as released) */
static u32 rows_live(void)
{
	u32 n = 0;
	for (u32 i = 0; i < 1024; i++) {
		bool nz = false;
		for (u32 w = 0; w < 8 && D.rows[i].used; w++)
			nz |= D.rows[i].data[w] != 0;
		n += nz;
	}
	return n;
}

static void exec_omci(const u8 *f, u32 len)
{
	u8 *req = malloc(len ? len : 1);       /* exact length: ASan sees any read past the frame */
	u8 *rsp = malloc(OMCI_FRAME_MAX);
	struct omci_msg m, r;
	bool parsed, existed = false;
	/* mib_reset rebuilds iff data sync != 0 or no snapshot (omcid.h mib_reset_ex; stock2 0x40c6cc): only a REBUILDING reset
	 * is held to the episode's first MIB size (an OLT may Set ONU data's MIB data sync to 0 - then the reset keeps the MIB) */
	bool rebuilds = g_mib.mib_data_sync != 0 || g_mib.copy_num == 0;
	int rc;
	memcpy(req, f, len);
	S->omci++;
	parsed = omci_parse(req, len, &m) == 0;
	if (parsed)
		existed = mib_me_find(&g_mib, m.class_id, m.instance) != NULL;
	if (g_trace && parsed)
		fprintf(stderr, "step %u REQ act %u cls %u inst 0x%04x %s\n", g_step, m.action, m.class_id, m.instance,
			existed ? "(exists)" : "");
	rc = msg_handle(&g_ctx, &g_mib, req, len, rsp, OMCI_FRAME_MAX);
	if (g_trace && rc > 0)
		fprintf(stderr, "        -> %d B result %u, MIB %u nodes\n", rc, rsp[m.extended ? 10 : 8], g_mib.me_count);
	if (rc < 0)
		soft("rsp-negative", "msg_handle returned %d", rc);
	if (rc > (int)OMCI_FRAME_MAX)
		soft("rsp-overflow", "msg_handle returned %d > %u", rc, OMCI_FRAME_MAX);
	if (rc <= 0 || !parsed) {
		if (rc > 0 && !parsed)
			soft("rsp-to-unparsable", "a reply (%d B) to a frame omci_parse refuses", rc);
		S->dropped++;
		free(req);
		free(rsp);
		return;
	}
	S->replies++;
	S->by_action[m.action & 31]++;
	if (omci_parse(rsp, (u32)rc, &r) != 0) {
		soft("rsp-parse", "reply of %d B to class %u action %u does not parse", rc, m.class_id, m.action);
	} else {
		u8 res = r.content_len ? r.content[0] : 0xff;
		u32 key;
		if (r.tci != m.tci || r.class_id != m.class_id || r.instance != m.instance || r.action != m.action || r.ak != m.ar ||
		    r.ar || r.extended != m.extended)
			soft("rsp-header", "req tci %04x cls %u inst %x act %u ext %d -> rsp tci %04x cls %u inst %x act %u ak %d ar %d",
			     m.tci, m.class_id, m.instance, m.action, m.extended, r.tci, r.class_id, r.instance, r.action, r.ak, r.ar);
		if (r.mic_bad)
			soft("rsp-mic", "reply to class %u action %u: MIC wrong", m.class_id, m.action);
		if (!r.extended && rc != (int)OMCI_BASELINE_LEN)
			soft("rsp-len", "baseline reply of %d B", rc);
		if (r.extended && rc != (int)(OMCI_EXT_HDR_LEN + r.content_len + OMCI_MIC_LEN))
			soft("rsp-len", "extended reply of %d B, content length %u", rc, r.content_len);
		if (m.action == 11 || m.action == 12 || m.action == 13 || m.action == 14)
			res = 0xfe;                      /* their byte 0 is a count / a class, not a result */
		else
			S->by_result[res & 15]++;
		if (res != OMCI_MR_UNKNOWN_ME)
			S->cls_ok[m.class_id >> 3] |= (u8)(1u << (m.class_id & 7));
		key = (((u32)m.class_id * 32u + m.action) * 16u + (res & 15u)) & ((1u << 23) - 1u);
		if (!(S->triple_bits[key >> 3] & (1u << (key & 7)))) {
			S->triple_bits[key >> 3] |= (u8)(1u << (key & 7));
			S->triples++;
		}
		/* the ME exists exactly as the reply says */
		if (m.action == OMCI_ACT_CREATE && !existed) {
			bool now = mib_me_find(&g_mib, m.class_id, m.instance) != NULL;
			if (res != OMCI_MR_OK && now)
				soft("create-fail-leaves-me", "Create %u/0x%x answered %u but the ME exists", m.class_id, m.instance, res);
			if (res == OMCI_MR_OK && !now)
				soft("create-ok-no-me", "Create %u/0x%x answered 0 but no ME", m.class_id, m.instance);
		}
		if (m.action == OMCI_ACT_DELETE && res == OMCI_MR_OK && mib_me_find(&g_mib, m.class_id, m.instance))
			soft("delete-ok-me-remains", "Delete %u/0x%x answered 0 but the ME remains", m.class_id, m.instance);
		if (m.action == OMCI_ACT_MIB_RESET && res == OMCI_MR_OK && m.class_id == 2 && m.instance == 0 &&
		    g_mib.mib_data_sync == 0 && g_storm_class < 0 && rebuilds) {
			if (S->nreset_sizes < 64)
				S->reset_sizes[S->nreset_sizes++] = g_mib.me_count;
			if (!g_first_reset_size)
				g_first_reset_size = g_mib.me_count;
			else if (g_mib.me_count != g_first_reset_size && !g_garble)   /* a garbled driver truncates a rebuild */
				soft("reset-size-drift", "MIB size after a MIB reset %u, the episode's first %u", g_mib.me_count,
				     g_first_reset_size);
		}
	}
	free(req);
	free(rsp);
}

static void run_tests_due(void)
{
	u8 frame[OMCI_FRAME_MAX];
	for (u32 i = 0; i < 8; i++) {
		int n;
		if (!g_tests[i].used || g_tests[i].due > g_now_ms)
			continue;
		g_tests[i].used = false;
		n = omcid_equip_test_result(&g_ctx, g_tests[i].cls, g_tests[i].inst, g_tests[i].tci, g_tests[i].dev, frame,
					    sizeof frame);
		S->tests_run++;
		if (n > 0)
			check_notify(frame, (u32)n, "Test result");
	}
}

static void exec_tick(u32 ms)
{
	u64 before = g_now_ms;
	g_now_ms += ms;
	S->ticks++;
	omcid_alarm_tick(&g_ctx, g_now_ms);
	if (g_now_ms / 1000 != before / 1000)
		omcid_pm_tick(&g_ctx, &g_mib, (u32)(g_now_ms - before));
	run_tests_due();
	(void)mib_copy_expire(&g_mib, g_now_ms);
	omci_mcc_tick(&g_ctx);
}

/* the storm checkpoints: 'C 0' = remember, 'C 1' = compare (the class is the arg's upper bits) */
static void exec_checkpoint(u32 arg)
{
	u32 cls = arg >> 1;
	if (!(arg & 1)) {
		g_storm_class = (int)cls;
		g_storm_me0 = g_mib.me_count;
		g_storm_gem0 = drv_live_gem();
		g_storm_meter0 = drv_live_meter();
		g_storm_rows0 = rows_live();
		g_storm_nrowkeys = 0;
		for (u32 i = 0; i < 1024; i++) {
			bool nz = false;
			for (u32 w = 0; w < 8 && D.rows[i].used; w++) nz |= D.rows[i].data[w] != 0;
			if (nz) { g_storm_rowkeys[g_storm_nrowkeys][0] = D.rows[i].id; g_storm_rowkeys[g_storm_nrowkeys++][1] = D.rows[i].idx; }
		}
		g_storm_peak = 0;
		return;
	}
	if (g_mib.me_count != g_storm_me0)
		soft("storm-me-leak", "class %u: MIB nodes %u before the Create/Delete cycle, %u after (peak %u)", cls,
		     g_storm_me0, g_mib.me_count, g_storm_peak);
	if (drv_live_gem() != g_storm_gem0 || drv_live_meter() != g_storm_meter0)
		soft("storm-drv-leak", "class %u: driver GEM ports %u -> %u, meters %u -> %u after a Create/Delete cycle", cls,
		     g_storm_gem0, drv_live_gem(), g_storm_meter0, drv_live_meter());
	if (rows_live() != g_storm_rows0) {
		char nl[200] = "";
		u32 k = 0;
		for (u32 i = 0; i < 1024 && k < 8; i++) {
			bool nz = false, had = false;
			for (u32 w = 0; w < 8 && D.rows[i].used; w++) nz |= D.rows[i].data[w] != 0;
			for (u32 j = 0; j < g_storm_nrowkeys && nz; j++)
				had |= g_storm_rowkeys[j][0] == D.rows[i].id && g_storm_rowkeys[j][1] == D.rows[i].idx;
			if (nz && !had) {
				snprintf(nl + strlen(nl), sizeof nl - strlen(nl), " table %u row %u w0 %08x;", D.rows[i].id, D.rows[i].idx,
					 D.rows[i].data[0]);
				k++;
			}
		}
		soft("storm-rows-leak", "class %u: non-zero GPE table rows %u -> %u after a Create/Delete cycle; new:%s", cls,
		     g_storm_rows0, rows_live(), nl);
	}
	if (g_storm_peak)
		storm_note("class %u: peak %u live; after the cycle MIB %+d, GEM %+d, meters %+d, table rows %+d", cls, g_storm_peak,
			   (int)g_mib.me_count - (int)g_storm_me0, (int)drv_live_gem() - (int)g_storm_gem0,
			   (int)drv_live_meter() - (int)g_storm_meter0, (int)rows_live() - (int)g_storm_rows0);
	g_storm_class = -1;
}

static void exec_record(char kind, u32 arg, const u8 *b, u32 n)
{
	struct itimerval it;
	memset(&it, 0, sizeof it);
	it.it_value.tv_sec = g_budget_ms / 1000;
	it.it_value.tv_usec = (g_budget_ms % 1000) * 1000;
	setitimer(ITIMER_REAL, &it, NULL);
	S->steps++;
	if (!strcmp(g_selftest, "hang") && g_step == 7)
		for (;;) pause();                                  /* POSITIVE CONTROL: a step that never returns */
	if (!strcmp(g_selftest, "asan") && g_step == 5) {
		volatile u8 *p = malloc(16);                       /* POSITIVE CONTROL: a heap read one byte past the end */
		D.planted_asan = p[16] != 0;
		free((void *)p);
	}
	switch (kind) {
	case 'O': exec_omci(b, n); break;
	case 'M': S->mcc++; { u8 *f = malloc(n ? n : 1); memcpy(f, b, n); (void)omci_mcc_rx(&g_ctx, f, n); free(f); } break;
	case 'T': exec_tick(arg); break;
	case 'E': {
		u8 *f = malloc(n ? n : 1);
		memcpy(f, b, n);
		S->events++;
		if (arg == OMCID_EV_INTERVAL_END)
			omcid_pm_interval_end_event(&g_ctx, &g_mib);
		else
			(void)omcid_alarm_onu_event(&g_ctx, arg, f, n);
		free(f);
		break;
	}
	case 'P': { u8 *f = malloc(n ? n : 1); memcpy(f, b, n); S->events++; (void)omcid_alarm_optic_event(&g_ctx, arg, f, n); free(f); break; }
	case 'C': exec_checkpoint(arg); break;
	case 'G': g_garble_on = arg != 0; break;
	default: break;
	}
	memset(&it, 0, sizeof it);
	setitimer(ITIMER_REAL, &it, NULL);
	if (g_storm_class >= 0) {
		u32 k = mib_class_count((u16)g_storm_class);
		if (k > g_storm_peak) g_storm_peak = k;
		if (k > S->storm_pool_peak) S->storm_pool_peak = k;
	}
	check_mib();
	if (!strcmp(g_selftest, "leak") && kind == 'O' && g_step % 50 == 25) {
		/* POSITIVE CONTROL of the storm / drift detectors: an ME made behind the dispatcher's back */
		const struct omcid_model_class *mc = NULL;
		for (u32 c = 0; c < g_mib.nclass && !mc; c++)
			if (!g_mib.classes[c].cls->actions[OMCI_ACT_CREATE])
				mc = omcid_model_find(g_mib.classes[c].class_id);
		if (mc)
			(void)mib_me_create(&g_mib, mc->class_id, (u16)(0x7000 + g_step), NULL);
	}
	if (!strcmp(g_selftest, "soft") && g_step == 3)
		soft("selftest-soft", "the planted soft finding");
	if (!strcmp(g_selftest, "netshape") && g_step == 3) {
		/* POSITIVE CONTROL: a request through the daemon's own hook table (omcid_uni_host_get) with an option omci_host
		 * does not take under its proto (a static address under dhcp) — net-shape must name it */
		static const struct omcid_net_opt o[3] = { { OMCID_NK_DEVICE, 1, { OMCID_NET_DEVICE, NULL } },
							   { OMCID_NK_PROTO, 1, { "dhcp", NULL } },
							   { OMCID_NK_IPADDR, 1, { "10.0.0.1", NULL } } };
		const struct omcid_uni_host *h = omcid_uni_host_get();
		if (h && h->net_set)
			(void)h->net_set(h->user, OMCID_NET_IPHOST, o, 3);
	}
}

/* ===================================================================================== generation */
static const struct me_class *pick_class(u8 action)
{
	u32 tries = 0;
	while (tries++ < 64) {
		u32 c = rnd(g_mib.nclass);
		const struct me_class *k = g_mib.classes[c].cls;
		if (!k)
			continue;
		if (action < OMCI_ACTIONS_NUM && k->actions[action])
			return k;
		if (tries > 48)
			return k;
	}
	return g_mib.classes[rnd(g_mib.nclass)].cls;
}

static u16 pick_ptr(void)
{
	/* a live instance id (attributes are often pointers) */
	if (g_mib.me_count && chance(85)) {
		for (u32 t = 0; t < 8; t++) {
			struct mib_node *nn = mib_node_at(&g_mib, rnd(mib_node_cap(&g_mib)));
			if (nn->used)
				return nn->me.instance;
		}
	}
	static const u16 iv[] = { 0, 1, 2, 0xff, 0x100, 0x101, 0x1ff, 0x7fff, 0x8000, 0x8001, 0xfffe, 0xffff };
	return chance(70) ? iv[rnd(sizeof iv / sizeof iv[0])] : (u16)rnd(65536);
}

static void gen_value(u8 *p, u32 sz)
{
	static const char *const meta[] = { "';id;'", "`id`", "$(id)", "a|b", "x\ny", "\"q\"", "\\", "%n%s", "../../etc" };
	u32 how = rnd(10);
	if (sz == 2 && how < 5) {
		u16 v = pick_ptr();
		p[0] = (u8)(v >> 8); p[1] = (u8)v;
		return;
	}
	if (sz == 1 && how < 6) {
		p[0] = (u8)(chance(70) ? rnd(8) : rnd(256));
		return;
	}
	if (sz > 4 && how < 4) {
		const char *s = meta[rnd(sizeof meta / sizeof meta[0])];
		for (u32 i = 0; i < sz; i++)
			p[i] = i < strlen(s) ? (u8)s[i] : (chance(50) ? 0 : (u8)('a' + rnd(26)));
		return;
	}
	if (how < 7) {
		static const u8 ev[] = { 0, 1, 0x7f, 0x80, 0xfe, 0xff };
		u8 e = ev[rnd(6)];
		for (u32 i = 0; i < sz; i++) p[i] = e;
		if (sz && chance(50)) p[sz - 1] = (u8)rnd(256);
		return;
	}
	for (u32 i = 0; i < sz; i++) p[i] = (u8)rnd(256);
}

static u16 attr_bit(u8 n) { return (u16)(0x8000u >> (n - 1)); }

/* the content of a request; returns its length */
static u32 gen_content(u8 action, const struct me_class *k, u8 *c, u32 cap, bool ext)
{
	u32 n = 0;
	switch (action) {
	case OMCI_ACT_CREATE: {
		for (u8 a = 0; k && a < k->nattr; a++) {
			const struct me_attr *at = &k->attrs[a];
			u32 sz = at->size;
			if (!(k->sbc_mask & attr_bit(at->number)))
				continue;
			if (chance(5)) sz = sz ? sz - 1 : 1;
			if (n + sz > cap) break;
			gen_value(c + n, sz);
			n += sz;
		}
		if (chance(10)) { u32 x = rnd(8); while (x-- && n < cap) c[n++] = (u8)rnd(256); }
		break;
	}
	case OMCI_ACT_SET: case OMCI_ACT_GET: case OMCI_ACT_GET_CURRENT: case OMCI_ACT_GET_NEXT: case OMCI_ACT_SET_TABLE: {
		u16 mask = 0;
		u32 nattr = k ? k->nattr : 16;
		if (chance(10)) mask = (u16)rnd(65536);                         /* masks beyond the attribute count */
		else if (chance(10)) mask = 0xffff;
		else for (u32 i = 0; i < 1 + rnd(3); i++) mask |= attr_bit((u8)(1 + rnd(nattr ? nattr : 1)));
		if (k && action != OMCI_ACT_GET && action != OMCI_ACT_GET_CURRENT && chance(70)) {
			/* writable ones for a Set */
			u16 wm = 0;
			for (u8 a = 0; a < k->nattr; a++)
				if (k->attrs[a].writable && chance(40)) wm |= attr_bit(k->attrs[a].number);
			if (wm) mask = wm;
		}
		c[n++] = (u8)(mask >> 8); c[n++] = (u8)mask;
		if (action == OMCI_ACT_GET_NEXT) {
			u16 seq = (u16)(chance(70) ? rnd(8) : rnd(65536));
			c[n++] = (u8)(seq >> 8); c[n++] = (u8)seq;
		}
		if (action == OMCI_ACT_SET || action == OMCI_ACT_SET_TABLE) {
			for (u8 b = 1; b <= 16; b++) {
				u32 sz = 4;
				if (!(mask & attr_bit(b))) continue;
				if (k)
					for (u8 a = 0; a < k->nattr; a++)
						if (k->attrs[a].number == b) sz = k->attrs[a].size;
				if (chance(5)) sz = rnd(sz + 3);                            /* sizes around the attribute's */
				if (action == OMCI_ACT_SET_TABLE && chance(50)) sz = sz * (1 + rnd(4));
				if (n + sz > cap) { if (chance(50)) break; sz = cap - n; }
				gen_value(c + n, sz);
				n += sz;
			}
		}
		break;
	}
	case OMCI_ACT_GET_ALL_ALARMS: c[n++] = (u8)rnd(3); break;
	case OMCI_ACT_GET_ALL_ALARMS_NEXT: case OMCI_ACT_MIB_UPLOAD_NEXT: {
		u16 seq = (u16)(chance(80) ? rnd(300) : rnd(65536));
		c[n++] = (u8)(seq >> 8); c[n++] = (u8)seq;
		break;
	}
	case OMCI_ACT_TEST: c[n++] = (u8)(chance(60) ? 7 : rnd(256)); while (n < 8 && n < cap) c[n++] = (u8)rnd(256); break;
	case OMCI_ACT_SYNC_TIME: {
		u16 y = (u16)(chance(70) ? 2000 + rnd(60) : rnd(65536));
		c[n++] = (u8)(y >> 8); c[n++] = (u8)y;
		for (u32 i = 0; i < 5; i++) c[n++] = (u8)(chance(70) ? rnd(60) : rnd(256));
		break;
	}
	case OMCI_ACT_REBOOT: c[n++] = (u8)(chance(70) ? rnd(3) : rnd(256)); break;
	case OMCI_ACT_SW_DL_START: {
		u32 sz = rnd(1u << 24);
		c[n++] = (u8)rnd(256);                                   /* window size - 1 */
		c[n++] = (u8)(sz >> 24); c[n++] = (u8)(sz >> 16); c[n++] = (u8)(sz >> 8); c[n++] = (u8)sz;
		c[n++] = (u8)rnd(3);
		for (u32 i = 0; i < 4; i++) c[n++] = (u8)rnd(256);
		break;
	}
	case OMCI_ACT_SW_DL_SECTION: {
		u32 sz = ext ? rnd(cap > 1 ? cap - 1 : 1) : 31;
		c[n++] = (u8)rnd(256);
		while (sz-- && n < cap) c[n++] = (u8)rnd(256);
		break;
	}
	case OMCI_ACT_SW_DL_END:
		for (u32 i = 0; i < 9 + rnd(4); i++) c[n++] = (u8)rnd(256);
		break;
	case OMCI_ACT_SW_ACTIVATE: c[n++] = (u8)rnd(3); break;
	default:
		if (chance(50)) for (u32 i = rnd(16); i && n < cap; i--) c[n++] = (u8)rnd(256);
		break;
	}
	if (n > cap) n = cap;
	return n;
}

static u8 g_prev[2048];
static u32 g_prev_len;

static u32 frame_omci(u8 *f, u32 cap, bool ext, u16 tci, u8 action, const struct me_class *k, u16 cls, u16 inst);

/* one OMCI frame into f; returns its length */
static u32 gen_omci(u8 *f, u32 cap)
{
	static const u8 acts[] = { 4, 4, 4, 6, 6, 8, 8, 8, 8, 9, 9, 9, 11, 12, 13, 14, 14, 14, 15, 18, 19, 20, 21, 22, 23,
				   24, 25, 26, 26, 28, 28, 29, 29, 5, 7, 10, 16, 17, 27, 30, 31, 0 };
	u8 action;
	bool ext = chance(20);
	const struct me_class *k;
	u16 cls, inst, tci = (u16)rnd(65536);
	u32 len;
	if (g_prev_len && chance(8)) {                    /* a mutation of the previous frame */
		len = g_prev_len;
		memcpy(f, g_prev, len);
		for (u32 i = 1 + rnd(4); i; i--) f[rnd(len)] ^= (u8)(1u << rnd(8));
		if (chance(30) && len > 8) len = 8 + rnd(len - 8);
		return len;
	}
	if (chance(4)) {                                   /* pure random bytes */
		len = chance(50) ? 48 : rnd(cap);
		for (u32 i = 0; i < len; i++) f[i] = (u8)rnd(256);
		if (len > 3 && chance(50)) f[3] = chance(50) ? OMCI_DEV_BASELINE : OMCI_DEV_EXTENDED;
		return len;
	}
	action = acts[rnd(sizeof acts)];
	if (action == 15) { k = NULL; cls = 2; inst = 0; if (chance(10)) cls = (u16)rnd(400); }
	else if (action == 13 || action == 14) { k = NULL; cls = 2; inst = 0; if (chance(5)) inst = (u16)rnd(4); }
	else {
		k = chance(92) ? pick_class(action) : NULL;
		cls = k ? k->class_id : (u16)(chance(50) ? rnd(400) : rnd(65536));
		{
			u16 have[FZ_INST_CAP];
			u32 nh = mib_instances(cls, have, FZ_INST_CAP);
			if (action == OMCI_ACT_CREATE)
				inst = (u16)(chance(60) ? rnd(16) + (chance(50) ? 0x100 : 1) : (nh && chance(30) ? have[rnd(nh)] : rnd(65536)));
			else
				inst = nh && chance(85) ? have[rnd(nh)] : pick_ptr();
		}
		if (action == 7 || action == 16) inst = (u16)rnd(4);
	}
	return frame_omci(f, cap, ext, tci, action, k, cls, inst);
}

/* the request's content and frame (baseline or extended, MIC right or wrong) for a chosen action / class / instance */
static u32 frame_omci(u8 *f, u32 cap, bool ext, u16 tci, u8 action, const struct me_class *k, u16 cls, u16 inst)
{
	u8 c[OMCI_EXT_CONTENT_MAX];
	u32 clen, len;
	clen = gen_content(action, k, c, ext ? OMCI_EXT_CONTENT_MAX : OMCI_BASELINE_CONTENT, ext);
	f[0] = (u8)(tci >> 8); f[1] = (u8)tci;
	f[2] = (u8)(action | OMCI_MT_AR);
	if (chance(3)) f[2] = (u8)(action | (rnd(8) << 5));                         /* AR clear / AK set / DB */
	f[3] = ext ? OMCI_DEV_EXTENDED : OMCI_DEV_BASELINE;
	f[4] = (u8)(cls >> 8); f[5] = (u8)cls; f[6] = (u8)(inst >> 8); f[7] = (u8)inst;
	if (!ext) {
		memset(f + 8, 0, 32);
		memcpy(f + 8, c, clen > 32 ? 32 : clen);
		f[40] = 0; f[41] = 0; f[42] = 0; f[43] = 0x28;
		{
			u32 mic = omci_mic_baseline(f);
			f[44] = (u8)(mic >> 24); f[45] = (u8)(mic >> 16); f[46] = (u8)(mic >> 8); f[47] = (u8)mic;
		}
		len = 48;
		if (chance(3)) f[47] ^= 1;
		if (chance(3)) len = 40 + rnd(8);                                        /* no / short MIC */
	} else {
		u32 lf = clen;
		if (chance(4)) lf = rnd(2100);                                           /* a lying length field */
		f[8] = (u8)(lf >> 8); f[9] = (u8)lf;
		memcpy(f + 10, c, clen);
		len = 10 + clen;
		if (chance(85) && len + 4 <= cap) {
			u32 mic = crc32_aal5(f, len);
			f[len] = (u8)(mic >> 24); f[len + 1] = (u8)(mic >> 16); f[len + 2] = (u8)(mic >> 8); f[len + 3] = (u8)mic;
			len += 4;
		}
	}
	memcpy(g_prev, f, len);
	g_prev_len = len;
	return len;
}

static u16 ip_csum(const u8 *p, u32 n)
{
	u32 s = 0;
	for (u32 i = 0; i + 1 < n; i += 2) s += (u32)p[i] << 8 | p[i + 1];
	while (s >> 16) s = (s & 0xffff) + (s >> 16);
	return (u16)~s;
}

/* one exception frame (OMCID_MCC_EXC_INDEX header + Ethernet + IPv4 IGMP or IPv6 MLD) */
static u32 gen_mcc(u8 *f, u32 cap)
{
	u32 hl = chance(80) ? 4 : 8, tags = rnd(3), n, l3;
	bool v6 = chance(35);
	u8 *e;
	memset(f, 0, cap > 400 ? 400 : cap);
	f[0] = (u8)rnd(256);
	f[1] = (u8)(rnd(4) << 6);                       /* the LAN port */
	f[2] = (u8)rnd(256);
	f[3] = (u8)(OMCID_MCC_EXC_INDEX | (hl == 8 ? 0x20 : 0) | (chance(25) ? 0xc0 : 0));   /* bits 7..6: direction */
	if (chance(50)) { f[4] = (u8)(0x80 | rnd(16)); f[5] = (u8)rnd(256); }   /* a C-VID */
	f[7] = (u8)(12 + 4 * tags);
	e = f + hl;
	e[0] = 0x01; e[1] = 0x00; e[2] = 0x5e; e[3] = 0; e[4] = 0; e[5] = (u8)rnd(4);
	e[6] = 0x02; e[11] = (u8)rnd(256);
	for (u32 t = 0; t < tags; t++) { e[12 + 4 * t] = 0x81; e[13 + 4 * t] = 0; e[14 + 4 * t] = (u8)rnd(16); e[15 + 4 * t] = (u8)rnd(256); }
	l3 = hl + 12 + 4 * tags;
	if (!v6) {
		u8 *ip = f + l3 + 2, *ig;
		u32 ihl = chance(85) ? 24 : 20, plen;
		f[l3] = 0x08; f[l3 + 1] = 0x00;
		ip[0] = (u8)(0x40 | (ihl / 4)); ip[8] = 1; ip[9] = 2;
		ip[12] = 192; ip[13] = 168; ip[14] = 1; ip[15] = (u8)(2 + rnd(4));
		ip[16] = 224; ip[17] = 0; ip[18] = 0; ip[19] = (u8)(chance(50) ? 22 : 1);
		if (ihl == 24) { ip[20] = 0x94; ip[21] = 4; }
		ig = ip + ihl;
		switch (rnd(5)) {
		case 0: ig[0] = 0x11; ig[1] = (u8)rnd(256); if (chance(50)) { ig[4] = 239; ig[7] = (u8)rnd(8); } plen = 8; break;
		case 1: ig[0] = 0x16; ig[4] = 239; ig[5] = (u8)rnd(4); ig[7] = (u8)rnd(8); plen = 8; break;
		case 2: ig[0] = 0x17; ig[4] = 239; ig[7] = (u8)rnd(8); plen = 8; break;
		default: {
			u32 nr = chance(80) ? 1 + rnd(4) : rnd(256), o = 8;
			ig[0] = 0x22; ig[6] = (u8)(nr >> 8); ig[7] = (u8)nr;
			for (u32 r = 0; r < nr && o + 8 + 8 < 300; r++) {
				u32 ns = chance(70) ? rnd(3) : rnd(256);
				ig[o] = (u8)(1 + rnd(6)); ig[o + 1] = (u8)(chance(90) ? 0 : rnd(256));
				ig[o + 2] = (u8)(ns >> 8); ig[o + 3] = (u8)ns;
				ig[o + 4] = 239; ig[o + 5] = (u8)rnd(4); ig[o + 7] = (u8)rnd(8);
				o += 8;
				for (u32 s = 0; s < ns && o + 4 < 300; s++) { ig[o] = 10; ig[o + 3] = (u8)rnd(256); o += 4; }
			}
			plen = o;
		}
		}
		{
			u16 ck = ip_csum(ig, plen);
			ig[2] = (u8)(ck >> 8); ig[3] = (u8)ck;
		}
		ip[2] = (u8)((ihl + plen) >> 8); ip[3] = (u8)(ihl + plen);
		if (chance(10)) { ip[2] = (u8)rnd(256); ip[3] = (u8)rnd(256); }
		{
			u16 ck = ip_csum(ip, ihl);
			ip[10] = (u8)(ck >> 8); ip[11] = (u8)ck;
		}
		n = l3 + 2 + ihl + plen;
	} else {
		u8 *ip = f + l3 + 2, *ml;
		u32 plen;
		f[l3] = 0x86; f[l3 + 1] = 0xdd;
		ip[0] = 0x60; ip[6] = 0; ip[7] = 1;
		ip[8] = 0xfe; ip[9] = 0x80; ip[23] = (u8)rnd(256);
		ip[24] = 0xff; ip[25] = 0x02; ip[39] = 0x16;
		/* hop-by-hop: next 58, len 0, router alert 05 02 00 00, padN */
		ip[40] = 58; ip[41] = 0; ip[42] = 5; ip[43] = 2; ip[44] = 0; ip[45] = 0; ip[46] = 1; ip[47] = 0;
		if (chance(10)) { ip[40] = (u8)(chance(50) ? 43 : 60); ip[41] = (u8)rnd(256); }
		ml = ip + 48;
		switch (rnd(4)) {
		case 0: ml[0] = 130; ml[4] = (u8)rnd(256); ml[5] = (u8)rnd(256); plen = 24; break;
		case 1: ml[0] = 131; ml[8] = 0xff; ml[9] = 0x0e; ml[23] = (u8)rnd(8); plen = 24; break;
		case 2: ml[0] = 132; ml[8] = 0xff; ml[9] = 0x0e; ml[23] = (u8)rnd(8); plen = 24; break;
		default: {
			u32 nr = chance(80) ? 1 + rnd(3) : rnd(256), o = 8;
			ml[0] = 143; ml[6] = (u8)(nr >> 8); ml[7] = (u8)nr;
			for (u32 r = 0; r < nr && o + 20 < 600; r++) {
				u32 ns = chance(70) ? rnd(3) : rnd(256);
				ml[o] = (u8)(1 + rnd(6)); ml[o + 2] = (u8)(ns >> 8); ml[o + 3] = (u8)ns;
				ml[o + 4] = 0xff; ml[o + 5] = 0x0e; ml[o + 19] = (u8)rnd(8);
				o += 20;
				for (u32 s = 0; s < ns && o + 16 < 600; s++) { ml[o] = 0x20; ml[o + 15] = (u8)rnd(256); o += 16; }
			}
			plen = o;
		}
		}
		{
			u32 pl = 8 + plen;
			if (chance(10)) pl = rnd(65536);
			ip[4] = (u8)(pl >> 8); ip[5] = (u8)pl;
		}
		n = l3 + 2 + 48 + plen;
	}
	if (n > cap) n = cap;
	if (chance(20)) for (u32 i = 1 + rnd(4); i; i--) f[rnd(n)] ^= (u8)(1u << rnd(8));
	if (chance(10)) n = rnd(n + 1);
	if (chance(3)) { n = rnd(cap); for (u32 i = 0; i < n; i++) f[i] = (u8)rnd(256); }
	return n;
}

static void do_rec(char kind, u32 arg, const u8 *b, u32 n)
{
	g_step++;
	log_rec(kind, arg, b, n);
	exec_record(kind, arg, b, n);
}

/*@ --iphost PCT (W1029): a Set of the OLT's IP host — ME 134 or ME 347, an instance the MIB holds — whose content is
 * gen_content's (writable attributes, hostile values) — the path that hands netifd a request (OMCID-FIX(ip host via netifd),
 * hk_net_set's net-shape). At random a Set reaches 134 / 347 about once in 40 episodes, too rarely for a 12-episode smoke;
 * 0 (the default) draws no extra random number, so every other run's sequence is the one it was. false = neither class has
 * an instance in this MIB. */
static bool gen_iphost(u8 *f, u32 cap, u32 *n)
{
	static const u16 cls_ip[2] = { 134, 347 };
	u16 have[FZ_INST_CAP];
	u32 w = rnd(2), nh = mib_instances(cls_ip[w], have, FZ_INST_CAP);
	const struct me_class *k = NULL;
	if (!nh) {                                       /* the other class when the drawn one has no instance */
		w ^= 1u;
		nh = mib_instances(cls_ip[w], have, FZ_INST_CAP);
	}
	if (!nh)
		return false;
	for (u32 c = 0; c < g_mib.nclass && !k; c++)
		if (g_mib.classes[c].class_id == cls_ip[w])
			k = g_mib.classes[c].cls;
	if (!k)
		return false;
	{
		bool ext = chance(20);
		u16 tci = (u16)rnd(65536);
		*n = frame_omci(f, cap, ext, tci, OMCI_ACT_SET, k, cls_ip[w], have[rnd(nh)]);
	}
	return true;
}

static void gen_step(void)
{
	static u8 f[OMCI_FRAME_MAX + 64];
	u32 r, n;
	if (g_iphost_pct && rnd(100) < g_iphost_pct && gen_iphost(f, OMCI_FRAME_MAX, &n)) {
		do_rec('O', 0, f, n);
		return;
	}
	r = rnd(100);
	if (r < 88 - g_mcc_pct) {
		n = gen_omci(f, OMCI_FRAME_MAX);
		do_rec('O', 0, f, n);
	} else if (r < 88) {
		n = gen_mcc(f, 1600);
		do_rec('M', 0, f, n);
	} else if (r < 94) {
		static const u32 jumps[] = { 1, 10, 100, 500, 1000, 1001, 5000, 60000, 61000, 900000, 3600000 };
		do_rec('T', jumps[rnd(sizeof jumps / sizeof jumps[0])], NULL, 0);
	} else if (r < 98) {
		static const u32 ids[] = { 3, 13, 13, 14, 18, 20, 21, 4, 0, 99 };
		u32 id = ids[rnd(sizeof ids / sizeof ids[0])];
		n = chance(80) ? 20 + rnd(12) : rnd(64);
		for (u32 i = 0; i < n; i++) f[i] = (u8)(chance(60) ? 0 : rnd(chance(50) ? 6 : 256));
		do_rec('E', id, f, n);
	} else {
		n = rnd(16);
		for (u32 i = 0; i < n; i++) f[i] = (u8)rnd(256);
		do_rec('P', rnd(40), f, n);
	}
}

/* a MIB reset frame (baseline) */
static u32 mk_frame(u8 *f, u16 tci, u8 action, u16 cls, u16 inst, const u8 *c, u32 clen)
{
	return (u32)omci_frame_baseline(f, tci, (u8)(action | OMCI_MT_AR), cls, inst, c, clen);
}

/* one Create of k at inst with image c (cl bytes) -> did the ME appear? */
static bool storm_create(const struct me_class *k, u16 inst, u16 tci, const u8 *c, u32 cl)
{
	u8 f[64];
	do_rec('O', 0, f, mk_frame(f, tci, OMCI_ACT_CREATE, k->class_id, inst, c, cl));
	return mib_me_find(&g_mib, k->class_id, inst) != NULL;
}
static void storm_delete_all(const struct me_class *k)
{
	u8 f[64];
	for (u32 i = 0; i < OMCID_MIB_POOL + 8; i++) {
		u16 inst = (u16)(0x2000 + i);
		if (mib_me_find(&g_mib, k->class_id, inst))
			do_rec('O', 0, f, mk_frame(f, (u16)(0x6000 + i), OMCI_ACT_DELETE, k->class_id, inst, NULL, 0));
	}
}

/* STORMS: for every class with Create + Delete, find a set-by-create image the class accepts (a few random ones; pointers
 * drawn from live MEs), then two Create/Delete cycles of up to 40 instances (checkpoints around each); then ONE class fills
 * the pool until four consecutive Creates fail, and is deleted again. */
static void gen_storm(void)
{
	u8 c[32];
	const struct me_class *fill = NULL;
	u8 fill_c[32];
	u32 fill_cl = 0;
	S->storm_runs++;
	for (u32 ci = 0; ci < g_mib.nclass; ci++) {
		const struct me_class *k = g_mib.classes[ci].cls;
		u32 cl = 0;
		bool ok = false;
		if (!k || !k->actions[OMCI_ACT_CREATE] || !k->actions[OMCI_ACT_DELETE])
			continue;
		for (u32 t = 0; t < 24 && !ok; t++) {
			cl = 0;
			for (u8 a = 0; a < k->nattr; a++)
				if ((k->sbc_mask & attr_bit(k->attrs[a].number)) && cl + k->attrs[a].size <= 32) {
					u32 sz = k->attrs[a].size;
					memset(c + cl, 0, sz);                                /* the all-zero image first */
					if (t && sz == 2) {
						u16 v = chance(70) ? pick_ptr() : (u16)rnd(4);
						c[cl] = (u8)(v >> 8); c[cl + 1] = (u8)v;
					} else if (t && sz == 1) {
						c[cl] = (u8)(chance(80) ? rnd(4) : rnd(256));
					} else if (t && chance(50)) {
						gen_value(c + cl, sz);
					}
					cl += sz;
				}
			ok = storm_create(k, 0x2000, (u16)(0x3000 + t), c, cl);
			storm_delete_all(k);
		}
		if (!ok) {
			storm_note("class %u: no Create image accepted in 24 tries (not stormed)", k->class_id);
			continue;
		}
		if (!fill || chance(20)) { fill = k; memcpy(fill_c, c, sizeof c); fill_cl = cl; }
		for (u32 cy = 0; cy < 2; cy++) {
			u32 fails = 0;
			do_rec('C', (u32)k->class_id << 1, NULL, 0);
			for (u32 i = 0; i < 40 && fails < 4; i++)
				fails = storm_create(k, (u16)(0x2000 + i), (u16)(0x4000 + i), c, cl) ? 0 : fails + 1;
			storm_delete_all(k);
			do_rec('C', ((u32)k->class_id << 1) | 1, NULL, 0);
		}
	}
	if (fill) {
		u32 fails = 0;
		do_rec('C', (u32)fill->class_id << 1, NULL, 0);
		for (u32 i = 0; i < OMCID_MIB_POOL + 8 && fails < 4; i++)
			fails = storm_create(fill, (u16)(0x2000 + i), (u16)(0x4000 + i), fill_c, fill_cl) ? 0 : fails + 1;
		if (g_mib.me_count >= OMCID_MIB_POOL)
			S->storm_cap_hits++;
		storm_note("pool fill with class %u: MIB nodes %u (static part %u, grown capacity %u) when the fill stopped",
			   fill->class_id, g_mib.me_count, OMCID_MIB_POOL, mib_node_cap(&g_mib));
		storm_delete_all(fill);
		do_rec('C', ((u32)fill->class_id << 1) | 1, NULL, 0);
	}
}

static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

/* a saved episode: header + records (kind arg hex); only records whose index is in keep[] (NULL = all) run */
struct rec { char kind; u32 arg; u8 *b; u32 n; };
static struct rec *g_recs;
static u32 g_nrec;

static int load_episode_into(const char *path, char *tmpl, u32 tcap, struct rec **out, u32 *nout)
{
	FILE *fp = fopen(path, "r");
	static char line[REC_MAX_BYTES + 64];
	if (!fp) {
		fprintf(stderr, "omcid_fuzz: BROKEN PROBE: episode file %s: %s\n", path, strerror(errno));
		return -2;
	}
	struct rec *recs = calloc(MAX_REC, sizeof *recs);
	u32 nrec = 0;
	tmpl[0] = 0;
	while (fgets(line, sizeof line, fp)) {
		char *p;
		if (line[0] == '#') {
			char *t = strstr(line, "template="), *s = strstr(line, "seed="), *e = strstr(line, "episode="),
			     *g = strstr(line, "garble=");
			if (t) { u32 k = 0; t += 9; while (*t && *t != ' ' && *t != '\n' && k + 1 < tcap) tmpl[k++] = *t++; tmpl[k] = 0; }
			if (s && out == &g_recs) g_seed = strtoull(s + 5, NULL, 10);       /* a replay only: a prefix's header */
			if (e && out == &g_recs) g_ep = (u32)strtoul(e + 8, NULL, 10);     /* never touches the run's seed */
			if (g && out == &g_recs) g_garble = (u32)strtoul(g + 7, NULL, 10);
			continue;
		}
		if (nrec >= MAX_REC || !line[0] || line[1] != ' ')
			continue;
		recs[nrec].kind = line[0];
		recs[nrec].arg = (u32)strtoul(line + 2, &p, 10);
		while (*p == ' ') p++;
		{
			u32 L = 0;
			u8 *b = malloc(strlen(p) / 2 + 1);
			while (hexval(p[0]) >= 0 && hexval(p[1]) >= 0) { b[L++] = (u8)(hexval(p[0]) << 4 | hexval(p[1])); p += 2; }
			recs[nrec].b = b;
			recs[nrec].n = L;
		}
		nrec++;
	}
	fclose(fp);
	*out = recs;
	*nout = nrec;
	if (!tmpl[0] || !nrec) {
		fprintf(stderr, "omcid_fuzz: BROKEN PROBE: episode file %s: no header / no record\n", path);
		return -2;
	}
	return 0;
}

static int load_episode(const char *path, char *tmpl, u32 tcap)
{
	return load_episode_into(path, tmpl, tcap, &g_recs, &g_nrec);
}

/* --prefix: recorded OLT sessions (omcid_corpus.py) run at the start of an episode, so the generated steps meet a MIB the
 * way a real OLT provisioned it (bridges, GEM ports, VLAN rules) */
struct prefix { char tmpl[400]; struct rec *recs; u32 n; char name[200]; };
static struct prefix g_pfx[32];
static u32 g_npfx;
static int g_cur_pfx = -1;

/* ===================================================================================== the episode (child) */
static int child_episode(u32 steps, bool storm)
{
	u8 f[64];
	char hdr[700];
	const struct prefix *px = g_cur_pfx >= 0 ? &g_pfx[g_cur_pfx] : NULL;
	int rc;
	if (px)
		g_tmpl_path = px->tmpl;
	rc = setup(g_tmpl_path);
	if (rc)
		return 2;
	snprintf(hdr, sizeof hdr, "# omcid_fuzz v1 seed=%llu episode=%u template=%s garble=%u storm=%d prefix=%s\n",
		 (unsigned long long)g_seed, g_ep, g_tmpl_path, g_garble, storm, px ? px->name : "-");
	log_line(hdr);
	/* the OLT's session opening: MIB reset, then a MIB upload */
	do_rec('O', 0, f, mk_frame(f, 1, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0));
	do_rec('O', 0, f, mk_frame(f, 2, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0));
	if (px) {
		do_rec('G', 0, NULL, 0);       /* the recorded provisioning on a clean driver; the garbling starts after it */
		for (u32 i = 0; i < px->n; i++)
			do_rec(px->recs[i].kind, px->recs[i].arg, px->recs[i].b, px->recs[i].n);
		do_rec('G', 1, NULL, 0);
		steps += px->n;
	}
	if (storm) {
		do_rec('G', 0, NULL, 0);       /* storms on a clean driver: a refused GEM_PORT_DELETE is not a leak of ours */
		gen_storm();
		do_rec('G', 1, NULL, 0);
	}
	while (g_step < steps) {
		gen_step();
		if (chance(1))      /* an OLT re-ranging: a MIB reset mid-episode */
			do_rec('O', 0, f, mk_frame(f, (u16)rnd(65536), OMCI_ACT_MIB_RESET, 2, 0, NULL, 0));
	}
	S->episodes++;
	return 0;
}

static int child_replay(const char *tmpl, const u8 *keep)
{
	g_replaying = true;
	if (setup(tmpl))
		return 2;
	for (u32 i = 0; i < g_nrec; i++) {
		if (keep && !keep[i])
			continue;
		g_step++;
		log_rec(g_recs[i].kind, g_recs[i].arg, g_recs[i].b, g_recs[i].n);
		exec_record(g_recs[i].kind, g_recs[i].arg, g_recs[i].b, g_recs[i].n);
	}
	return 0;
}

/* ===================================================================================== the parent */
struct outcome { int kind; int code; char sig[400]; };   /* kind 0 ok, 1 fatal, 2 broken, 3 soft (strict) */

/* the signature of a fatal finding, from the child's status + its stderr */
static void unaddr(char *s)
{
	/* addresses differ run to run (ASLR): every 0x<hex> becomes 0x? so a signature names the defect, not the run */
	char out[512];
	u32 w = 0;
	for (const char *r = s; *r && w + 4 < sizeof out;) {
		if (r[0] == '0' && r[1] == 'x' && isxdigit((unsigned char)r[2])) {
			out[w++] = '0'; out[w++] = 'x'; out[w++] = '?';
			r += 2;
			while (isxdigit((unsigned char)*r)) r++;
		} else {
			out[w++] = *r++;
		}
	}
	out[w] = 0;
	strcpy(s, out);     /* never longer than the input */
}

static void signature(int status, const char *errpath, struct outcome *o)
{
	FILE *fp = fopen(errpath, "r");
	char line[1024], first[200] = "", frame[200] = "", anyframe[200] = "";
	o->sig[0] = 0;
	if (fp) {
		while (fgets(line, sizeof line, fp)) {
			char *x;
			line[strcspn(line, "\n")] = 0;
			if (!first[0] && (x = strstr(line, "ERROR: AddressSanitizer: ")))
				snprintf(first, sizeof first, "%.150s", x);
			else if (!first[0] && strstr(line, ": runtime error: "))
				snprintf(first, sizeof first, "%.190s", line);      /* file:line:col: runtime error: what */
			if (first[0] && strstr(line, "    #") && (x = strstr(line, " in "))) {
				if (!anyframe[0])
					snprintf(anyframe, sizeof anyframe, "%.150s", x + 4);
				if (!frame[0] && strstr(line, "src/omcid/"))
					snprintf(frame, sizeof frame, "%.150s", x + 4);
			}
		}
		fclose(fp);
	}
	if (WIFSIGNALED(status) && WTERMSIG(status) == SIGALRM)
		snprintf(o->sig, sizeof o->sig, "TIMEOUT (a step over --step-budget-ms)");
	else if (first[0])
		snprintf(o->sig, sizeof o->sig, "%.190s @ %.190s", first, frame[0] ? frame : anyframe[0] ? anyframe : "?");
	else if (WIFSIGNALED(status))
		snprintf(o->sig, sizeof o->sig, "SIGNAL %d", WTERMSIG(status));
	else
		snprintf(o->sig, sizeof o->sig, "EXIT %d", WEXITSTATUS(status));
	unaddr(o->sig);
}

static bool g_strict_soft;

static struct outcome run_child(int mode, u32 steps, bool storm, const char *tmpl, const u8 *keep, const char *logpath,
				const char *errpath)
{
	struct outcome o = { 0, 0, "" };
	int status = 0;
	pid_t pid;
	fflush(stdout);
	fflush(stderr);
	pid = fork();
	if (pid == 0) {
		int e = open(errpath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (e >= 0) { dup2(e, 2); close(e); }
		g_log = open(logpath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		snprintf(g_log_path, sizeof g_log_path, "%s", logpath);
		g_rng = g_seed * 0x100000001b3ull + g_ep * 0x9e3779b9ull + 1;
		g_drng = g_rng ^ 0xa5a5a5a5deadbeefull;
		if (mode == 0) {
			u32 before = S->nsoft;
			int rc = child_episode(steps, storm);
			if (rc == 0 && g_strict_soft && S->nsoft != before)
				rc = EXIT_SOFT;
			_exit(rc);
		} else {
			int rc = child_replay(tmpl, keep);
			_exit(rc);
		}
	}
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
		;
	if (WIFEXITED(status) && WEXITSTATUS(status) == 0) { o.kind = 0; return o; }
	if (WIFEXITED(status) && WEXITSTATUS(status) == 2) { o.kind = 2; return o; }
	if (WIFEXITED(status) && WEXITSTATUS(status) == EXIT_SOFT) { o.kind = 3; snprintf(o.sig, sizeof o.sig, "SOFT"); return o; }
	o.kind = 1;
	signature(status, errpath, &o);
	return o;
}

static int copy_file(const char *src, const char *dst)
{
	char buf[65536];
	ssize_t r;
	int in = open(src, O_RDONLY), out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (in < 0 || out < 0) { if (in >= 0) close(in); if (out >= 0) close(out); return -1; }
	while ((r = read(in, buf, sizeof buf)) > 0)
		if (write(out, buf, (size_t)r) != r) break;
	close(in);
	close(out);
	return 0;
}

/* ddmin over the records of a saved episode: the smallest subset that still fails with the same signature */
static u32 shrink(const char *repro, const char *sig, const char *minpath)
{
	char tmpl[400], lp[600], ep[600];
	u8 *keep;
	u32 n, chunk, live, tries = 0;
	bool was_replaying = g_replaying;
	if (load_episode(repro, tmpl, sizeof tmpl))
		return 0;
	n = g_nrec;
	keep = malloc(n);
	memset(keep, 1, n);
	live = n;
	snprintf(lp, sizeof lp, "%s/shrink.log", g_out);
	snprintf(ep, sizeof ep, "%s/shrink.err", g_out);
	g_replaying = true;
	for (chunk = n / 2; chunk >= 1; chunk /= 2) {
		for (u32 start = 0; start < n && tries < 400; start += chunk) {
			u8 *trial = malloc(n);
			u32 removed = 0;
			struct outcome o;
			memcpy(trial, keep, n);
			for (u32 i = start; i < start + chunk && i < n; i++)
				if (trial[i]) { trial[i] = 0; removed++; }
			if (!removed) { free(trial); continue; }
			tries++;
			o = run_child(1, 0, false, tmpl, trial, lp, ep);
			if (o.kind == 1 && !strcmp(o.sig, sig)) {
				memcpy(keep, trial, n);
				live -= removed;
			}
			free(trial);
		}
		if (chunk == 1)
			break;
	}
	/* write the minimal episode */
	{
		FILE *fp = fopen(minpath, "w");
		if (fp) {
			fprintf(fp, "# omcid_fuzz v1 seed=%llu episode=%u template=%s garble=%u shrunk-from=%u\n",
				(unsigned long long)g_seed, g_ep, tmpl, g_garble, n);
			for (u32 i = 0; i < n; i++) {
				static char hx[4200];
				if (!keep[i]) continue;
				hexput(hx, g_recs[i].b, g_recs[i].n > 2048 ? 2048 : g_recs[i].n);
				fprintf(fp, "%c %u %s\n", g_recs[i].kind, g_recs[i].arg, hx);
			}
			fclose(fp);
		}
	}
	g_replaying = was_replaying;
	free(keep);
	return live;
}

static void slug(const char *s, char *o, u32 cap)
{
	u32 k = 0;
	for (; *s && k + 1 < cap && k < 48; s++)
		o[k++] = ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9')) ? *s : '_';
	o[k] = 0;
}

static void report(double secs)
{
	u32 cls_ok = 0;
	for (u32 i = 0; i < sizeof S->cls_ok; i++) cls_ok += (u32)__builtin_popcount(S->cls_ok[i]);
	printf("omcid_fuzz: %llu episodes, %llu steps in %.1f s: %llu OMCI frames (%llu answered, %llu dropped), %llu MCC frames "
	       "(%llu re-injected), %llu driver events, %llu clock steps, %llu notifications, %llu Test results\n",
	       (unsigned long long)S->episodes, (unsigned long long)S->steps, secs, (unsigned long long)S->omci,
	       (unsigned long long)S->replies, (unsigned long long)S->dropped, (unsigned long long)S->mcc,
	       (unsigned long long)S->mcc_sent, (unsigned long long)S->events, (unsigned long long)S->ticks,
	       (unsigned long long)S->notify, (unsigned long long)S->tests_run);
	printf("   netifd requests (OMCID-FIX(ip host via netifd)): ME 134 omci_host %llu set / %llu remove, ME 347 omci_host6 "
	       "%llu set / %llu remove\n", (unsigned long long)S->net_set[0], (unsigned long long)S->net_remove[0],
	       (unsigned long long)S->net_set[1], (unsigned long long)S->net_remove[1]);
	printf("   driver calls %llu (%llu garbled); classes answered other than 'unknown ME': %u; distinct (class, action, "
	       "result): %u; max MIB nodes %u / %u; max snapshot entries %u / %u\n",
	       (unsigned long long)S->ioctls, (unsigned long long)S->garbled, cls_ok, S->triples, S->max_me, OMCID_MIB_POOL,
	       S->max_copy, OMCID_MIB_COPY_MAX);
	printf("   results:");
	for (u32 i = 0; i < 16; i++) if (S->by_result[i]) printf(" %u:%llu", i, (unsigned long long)S->by_result[i]);
	printf("\n   actions answered:");
	for (u32 i = 0; i < 32; i++) if (S->by_action[i]) printf(" %u:%llu", i, (unsigned long long)S->by_action[i]);
	printf("\n   storms %u (the MIB grew past its static pool %u times, peak live instances of one class %u)\n", S->storm_runs,
	       S->storm_cap_hits, S->storm_pool_peak);
	for (u32 i = 0; i < S->nstorm_note; i++)
		printf("      %4ux %s\n", S->storm_note_n[i], S->storm_note[i]);
	printf("   MIB size after each rebuilding MIB reset (first %u):", S->nreset_sizes);
	for (u32 i = 0; i < S->nreset_sizes; i++) printf(" %u", S->reset_sizes[i]);
	printf("\n   per-class peak live instances (classes with > 1):");
	for (u32 c = 0, k = 0; c < 65536; c++)
		if (S->cls_seen_max[c] > 1) printf("%s%u:%u", k++ % 12 ? " " : "\n      ", c, S->cls_seen_max[c]);
	printf("\n");
	if (!S->nsoft)
		printf("   soft findings: none\n");
	for (u32 i = 0; i < S->nsoft; i++)
		printf("   SOFT %-24s x%llu  first: %s\n", S->soft_name[i], (unsigned long long)S->soft_count[i], S->soft_repro[i]);
}

static void usage(void)
{
	fprintf(stderr, "usage: omcid_fuzz [--seed N] [--iters N | --seconds T] [--episode-len N] [--template P[,P...]]\n"
		"                  [--out DIR] [--step-budget-ms MS] [--garble PCT] [--storm-every N] [--no-shrink]\n"
		"                  [--strict-soft] [--mcc-pct N] [--iphost PCT] [--quiet]\n"
		"       (--prefix F[,F...] | DIR: recorded OLT sessions, omcid_corpus.py, run before 2 of every 3 episodes)\n"
		"       omcid_fuzz --replay FILE [--out DIR]\n"
		"       omcid_fuzz --selftest asan|hang|leak|soft|netshape [--out DIR]\n");
}

int main(int argc, char **argv)
{
	u64 iters = 0, seconds = 0;
	u32 eplen = 400, storm_every = 6;
	int garble = -1;
	bool do_shrink = true;
	const char *replay = NULL, *prefixes = NULL, *tmpls = "src/omcid/test/fixtures/mibs/data_1g_8q_us1280_ds512.ini";
	char *tlist[16];
	u32 nt = 0;
	struct timespec t0, t1;
	int rc = 0;
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
		if (!strcmp(a, "--seed") && v) { g_seed = strtoull(v, NULL, 0); i++; }
		else if (!strcmp(a, "--iters") && v) { iters = strtoull(v, NULL, 0); i++; }
		else if (!strcmp(a, "--seconds") && v) { seconds = strtoull(v, NULL, 0); i++; }
		else if (!strcmp(a, "--episode-len") && v) { eplen = (u32)strtoul(v, NULL, 0); i++; }
		else if (!strcmp(a, "--template") && v) { tmpls = v; i++; }
		else if (!strcmp(a, "--out") && v) { snprintf(g_out, sizeof g_out, "%s", v); i++; }
		else if (!strcmp(a, "--step-budget-ms") && v) { g_budget_ms = (u32)strtoul(v, NULL, 0); i++; }
		else if (!strcmp(a, "--garble") && v) { garble = (int)strtol(v, NULL, 0); i++; }
		else if (!strcmp(a, "--storm-every") && v) { storm_every = (u32)strtoul(v, NULL, 0); i++; }
		else if (!strcmp(a, "--replay") && v) { replay = v; i++; }
		else if (!strcmp(a, "--prefix") && v) { prefixes = v; i++; }
		else if (!strcmp(a, "--mcc-pct") && v) { g_mcc_pct = (u32)strtoul(v, NULL, 0); i++; if (g_mcc_pct > 88) g_mcc_pct = 88; }
		else if (!strcmp(a, "--selftest") && v) { g_selftest = v; i++; }
		else if (!strcmp(a, "--iphost") && v) { g_iphost_pct = (u32)strtoul(v, NULL, 0); i++; if (g_iphost_pct > 100) g_iphost_pct = 100; }
		else if (!strcmp(a, "--no-shrink")) do_shrink = false;
		else if (!strcmp(a, "--strict-soft")) g_strict_soft = true;
		else if (!strcmp(a, "--quiet")) g_quiet = true;
		else { usage(); fprintf(stderr, "omcid_fuzz: BROKEN PROBE: unknown argument %s\n", a); return 2; }
	}
	if (g_selftest[0] && strcmp(g_selftest, "asan") && strcmp(g_selftest, "hang") && strcmp(g_selftest, "leak") &&
	    strcmp(g_selftest, "soft") && strcmp(g_selftest, "netshape")) {
		usage();
		fprintf(stderr, "omcid_fuzz: BROKEN PROBE: unknown --selftest %s\n", g_selftest);
		return 2;
	}
	if (eplen < 3 || eplen > MAX_REC - 4000) { fprintf(stderr, "omcid_fuzz: BROKEN PROBE: --episode-len %u\n", eplen); return 2; }
	if (g_selftest[0]) {
		iters = !strcmp(g_selftest, "leak") ? 0 : 1;
		eplen = 60;
		if (!strcmp(g_selftest, "leak")) { iters = 1; storm_every = 1; eplen = 120; }
		if (!strcmp(g_selftest, "soft") || !strcmp(g_selftest, "netshape")) g_strict_soft = true;
		if (!strcmp(g_selftest, "hang")) g_budget_ms = 1000;
	}
	if (!iters && !seconds && !replay)
		iters = 20;
	mkdir(g_out, 0755);
	g_trace = getenv("OMCID_FUZZ_TRACE") && getenv("OMCID_FUZZ_TRACE")[0] == '1';
	S = mmap(NULL, sizeof *S, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (S == MAP_FAILED) { perror("mmap"); return 2; }
	memset(S, 0, sizeof *S);
	{
		char *dup = strdup(tmpls), *sv = NULL;
		for (char *t = strtok_r(dup, ",", &sv); t && nt < 16; t = strtok_r(NULL, ",", &sv))
			tlist[nt++] = t;
	}
	if (prefixes) {
		char *dup = strdup(prefixes), *sv = NULL;
		struct stat st;
		if (stat(prefixes, &st) == 0 && S_ISDIR(st.st_mode)) {          /* a directory: every *.txt in it, sorted */
			struct dirent **nl;
			int nn = scandir(prefixes, &nl, NULL, alphasort);
			size_t cap = 1;
			char *lst;
			for (int i = 0; i < nn; i++) cap += strlen(prefixes) + strlen(nl[i]->d_name) + 2;
			lst = calloc(1, cap);
			for (int i = 0; i < nn; i++) {
				size_t L = strlen(nl[i]->d_name);
				if (L > 4 && !strcmp(nl[i]->d_name + L - 4, ".txt")) {
					if (lst[0]) strcat(lst, ",");
					strcat(lst, prefixes); strcat(lst, "/"); strcat(lst, nl[i]->d_name);
				}
				free(nl[i]);
			}
			if (nn > 0) free(nl);
			free(dup);
			dup = lst;
		}
		if (!dup[0]) { fprintf(stderr, "omcid_fuzz: BROKEN PROBE: --prefix %s: no file\n", prefixes); return 2; }
		for (char *t = strtok_r(dup, ",", &sv); t && g_npfx < 32; t = strtok_r(NULL, ",", &sv)) {
			struct prefix *px = &g_pfx[g_npfx];
			if (load_episode_into(t, px->tmpl, sizeof px->tmpl, &px->recs, &px->n))
				return 2;
			snprintf(px->name, sizeof px->name, "%s", strrchr(t, '/') ? strrchr(t, '/') + 1 : t);
			g_npfx++;
		}
	}
	clock_gettime(CLOCK_MONOTONIC, &t0);
	if (replay) {
		char tmpl[400], lp[600], ep[600];
		struct outcome o;
		if (load_episode(replay, tmpl, sizeof tmpl))
			return 2;
		snprintf(lp, sizeof lp, "%s/replay.log", g_out);
		snprintf(ep, sizeof ep, "%s/replay.err", g_out);
		g_replaying = true;
		o = run_child(1, 0, false, tmpl, NULL, lp, ep);
		clock_gettime(CLOCK_MONOTONIC, &t1);
		if (o.kind == 2) { fprintf(stderr, "omcid_fuzz: BROKEN PROBE: the replay's setup failed (see %s)\n", ep); return 2; }
		report((double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9);
		if (o.kind == 1) {
			printf("REPLAY FATAL: %s (stderr %s)\n", o.sig, ep);
			return 1;
		}
		printf("REPLAY: %u records, no fatal finding\n", g_nrec);
		return S->nsoft && g_strict_soft ? 1 : 0;
	}
	for (u64 e = 0;; e++) {
		char lp[600], ep[600];
		struct outcome o;
		bool storm = storm_every && (e % storm_every) == (u64)(storm_every - 1);
		if (iters && e >= iters)
			break;
		if (seconds) {
			clock_gettime(CLOCK_MONOTONIC, &t1);
			if ((u64)(t1.tv_sec - t0.tv_sec) >= seconds)
				break;
		}
		g_ep = (u32)e;
		g_tmpl_path = tlist[e % nt];
		g_cur_pfx = g_npfx && (e % 3) != 0 ? (int)((e / 3 * 2 + e % 3) % g_npfx) : -1;   /* 2 episodes in 3 start provisioned */
		g_garble = garble >= 0 ? (u32)garble : (e % 3 == 2 ? 5u : 0u);   /* every third episode: a noisy driver */
		snprintf(lp, sizeof lp, "%s/episode.log", g_out);
		snprintf(ep, sizeof ep, "%s/episode.err", g_out);
		o = run_child(0, eplen, storm, NULL, NULL, lp, ep);
		if (o.kind == 2) {
			char b[400] = "";
			FILE *fp = fopen(ep, "r");
			if (fp) { if (!fgets(b, sizeof b, fp)) b[0] = 0; fclose(fp); }
			fprintf(stderr, "omcid_fuzz: BROKEN PROBE: episode %llu could not start: %s", (unsigned long long)e, b);
			return 2;
		}
		if (o.kind == 3) {
			printf("omcid_fuzz: SOFT finding in episode %llu (--strict-soft)\n", (unsigned long long)e);
			rc = 1;
			break;
		}
		if (o.kind == 1) {
			char s[64], repro[700], err[700], minp[700];
			slug(o.sig, s, sizeof s);
			snprintf(repro, sizeof repro, "%s/crash-%s-seed%llu-ep%u.txt", g_out, s, (unsigned long long)g_seed, g_ep);
			snprintf(err, sizeof err, "%s/crash-%s-seed%llu-ep%u.err", g_out, s, (unsigned long long)g_seed, g_ep);
			snprintf(minp, sizeof minp, "%s/crash-%s-seed%llu-ep%u.min.txt", g_out, s, (unsigned long long)g_seed, g_ep);
			copy_file(lp, repro);
			copy_file(ep, err);
			printf("FATAL in episode %llu (seed %llu): %s\n   reproducer %s\n   sanitizer/stderr %s\n",
			       (unsigned long long)e, (unsigned long long)g_seed, o.sig, repro, err);
			if (do_shrink) {
				u32 live = shrink(repro, o.sig, minp);
				printf("   shrunk to %u record(s): %s  (replay: omcid_fuzz --replay %s)\n", live, minp, minp);
			}
			rc = 1;
			break;
		}
	}
	clock_gettime(CLOCK_MONOTONIC, &t1);
	report((double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9);
	if (!rc && !S->replies) {
		fprintf(stderr, "omcid_fuzz: BROKEN PROBE: no OMCI request was answered\n");
		return 2;
	}
	if (!rc && g_strict_soft && S->nsoft)
		rc = 1;
	if (g_selftest[0] && !strcmp(g_selftest, "leak") && S->nsoft)
		rc = 1;
	return rc;
}
