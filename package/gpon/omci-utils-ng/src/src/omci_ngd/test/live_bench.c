/* SPDX-License-Identifier: GPL-2.0-only */
/*@ live_bench.c — the live sampler's cost in instructions (TASKS #498 phase 1; IMPL_OMCI_NGD.md "§ live sampler"). MIPS only,
 * built with -DNGD_LIVE_BENCH (every path relative to the cwd, the PRODUCTION timing: FAST 1 s, SLOW 60 s).
 *
 *   live_bench <dir> <ticks> [--full-slow] [--idle]
 *     chdir(dir) (it holds ./proc/{stat,loadavg,meminfo,cpuinfo,cmdline,sys/...} and ./var/run/omci-ng/), optionally seed
 *     ./var/run/omci-ng/live_slow.bin with a FULL SLOW ring (1440 samples), start the sampler, then run <ticks> FAST ticks
 *     1 s apart, each after one `live` method call as a polling page makes it (since = the newest sample held: rpcd's steady
 *     live_get, W900 — the call is the heartbeat and renders its document; the reply's bytes go to a counter, not a socket;
 *     --idle: no call — no page, SLOW only). The 60th tick is also a SLOW tick.
 *   Run it under port_scoping/scripts/icount.py with ticks 0, N and N+1: the differences are the per-tick costs.
 *   No driver handle (-1): pon.state is null; the ioctl it saves is kernel time, which icount does not count anyway. */
#include "ngd.h"
#include "ngd_live.h"
#include "ngd_ubus.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>

static void lg(int pri, const char *fmt, ...) { (void)pri; (void)fmt; }

static u64 bt[NGD_LIVE_FAST_CAP], st_[NGD_LIVE_SLOW_CAP];
static s32 bv[NGD_LIVE_FAST_CAP * NGD_LIVE_MAX], sv[NGD_LIVE_SLOW_CAP * NGD_LIVE_SLOW_COLS];
static u8 bin[NGD_LIVE_BIN2_HDR + NGD_LIVE_SLOW_CAP * (8 + 4 * NGD_LIVE_SLOW_COLS)] __attribute__((aligned(8)));

/*@ a full SLOW ring of this boot in live_slow.bin, the version-2 file the daemon attaches where it is (W908: the version-1
 * image it converted until then is no longer read) */
static void seed_slow(u64 now)
{
	struct ngd_live B;
	s32 v[NGD_LIVE_MAX];
	ngd_live_init(&B, ngd_live_rows, NGD_LIVE_N, bt, bv, st_, sv, 0);
	u32 len = ngd_live_bin2_size(&B);
	if (len > sizeof bin) return;
	ngd_live_bin2_format(bin, &B);
	(void)ngd_live_bin2_attach(&B, bin, len, now);
	for (u32 i = 0; i < NGD_LIVE_SLOW_CAP; i++) {
		for (u32 r = 0; r < NGD_LIVE_MAX; r++) v[r] = (s32)(12345 + i * 7 + r);
		ngd_live_push(&B.slow, now - (u64)(NGD_LIVE_SLOW_CAP - i) * 60000u, v);
	}
	ngd_live_bin2_commit(bin, &B.slow);
	io_replace_file("./var/run/omci-ng/live_slow.bin", bin, len, 0644);
}

/* the reply of a `live` call, counted (the method's own renderer runs; libubus is not in the count) */ /*@ W900 */
static u64 reply_bytes;
static void r_u32(void *u, const char *n, uint32_t v) { (void)u; (void)n; (void)v; }
static void r_u64(void *u, const char *n, uint64_t v) { (void)u; (void)n; (void)v; }
static void r_bool(void *u, const char *n, bool v) { (void)u; (void)n; (void)v; }
static void r_str(void *u, const char *n, const char *v) { (void)u; (void)n; (void)v; }
static void r_aopen(void *u, const char *n) { (void)u; (void)n; }
static void r_aclose(void *u) { (void)u; }
static int r_topen(void *u, const char *n) { (void)u; (void)n; return 0; }
static int r_tput(void *u, const char *p, uint32_t n) { (void)u; (void)p; reply_bytes += n; return 0; }
static void r_tclose(void *u) { (void)u; }
static void r_tabort(void *u) { (void)u; }
static uint32_t r_troom(void *u) { (void)u; return NGD_UB_DOCS_MAX; }
static const struct ngd_ub_rb RB = { NULL, r_u32, r_u64, r_bool, r_str, r_aopen, r_aclose, r_topen, r_tput, r_tclose, r_tabort,
				     r_troom };

int main(int argc, char **argv)
{
	u32 n = 0;
	u64 now;
	bool full = false, idle = false;
	if (argc < 3 || chdir(argv[1]) || parse_u32_full(argv[2], 10, &n)) {
		io_write_str(2, "usage: live_bench <dir> <ticks> [--full-slow]\n");
		return 2;
	}
	for (int i = 3; i < argc; i++) {
		full |= str_eq(argv[i], "--full-slow");
		idle |= str_eq(argv[i], "--idle");
	}
	now = mono_ms();
	if (full) seed_slow(now);
	ngd_live_begin(now, getpid(), lg);
	for (u32 i = 1; i <= n; i++) {
		if (!idle) {
			struct ngd_ub_call c;
			memset(&c, 0, sizeof c);
			c.method = NGD_UB_M_LIVE;
			c.watch = true;
			c.have_since = i > 1;                    /* the page's first poll: no cursor; then the newest it holds */
			c.since = i > 2 ? i - 2u : 0u;
			if (ngd_live_api_live(&c, &RB)) return 1;
		}
		ngd_live_tick(now + (u64)i * 1000u, false);
	}
	if (getenv("LIVE_BENCH_BYTES")) printf("reply_bytes %llu\n", (unsigned long long)reply_bytes);
	return 0;
}
