/* SPDX-License-Identifier: GPL-2.0-only */
/*@ uenv_fault.c — fault injection into uenv_setvars (REVIEW_RT_ENV F1 regression; driven by tests/uenv_fault.py).
 *
 * Linked against a copy of rt/uenv.c compiled with -include tests/uenv_inject.h. Once armed (just before
 * uenv_setvars), every I/O call the write path makes is one numbered OP:
 *   O open  L lseek  w write(n>1)  o write(1 byte = the obsolete flag)  W write_all  P pwrite_all  p pread_full
 *   F fsync  I ioctl
 * usage: uenv_fault <cfg> <mode> [K[,M]] [bool|inc]
 *   count          run clean, print the op list ("ops=<kinds>")
 *   none           run clean
 *   die K          exit(99) BEFORE op K executes (a power cut / SIGKILL between op K-1 and op K)
 *   fail K[,M]     op K (and M) return -EIO without doing anything
 *   flip K         op K (a pread) is done, then one byte of the buffer it filled is flipped (a flaky read)
 *   torn K,F       W1036: a POWER LOSS INSIDE op K, a write (w / W / P): only part of it reaches the media, then exit(99) —
 *                  F 1 = its first byte, 2 = its first half, 3 = all but its last byte; a NOR program (w / W) also leaves
 *                  the byte at the cut HALF programmed (some of the bits it clears cleared: media & (new | 0x5a)); an erase
 *                  fill (P) stops after the prefix. (A SIGKILL — the 30-s bound of config_onu's `sfp_i2c -s` — stops a
 *                  process between system calls, `die K`; a kill inside one write is this case.)
 *   failreads K    from op K on, EVERY pread fails (the media cannot be read back at all)
 *   readback|obsolete|die-obsolete   W487's three named cases: flip the first pread, fail the 1-byte flag write,
 *                                    die before the 1-byte flag write
 *   open           only uenv_open (config checks: W487 F6)
 *   swap LINK      after uenv_open, rename(LINK, "t.bin") — the path now names another object — then set
 *                  (W487 F5: the write must be refused on the fd it would write)
 * It sets rt_probe=NEW and prints "rc=<r> written=<0|1> ops=<n>". Synthetic data only (tests/uenv_fault.py).
 * A 5th argument "batch" (W841, TASKS #639) sets instead the shape of `omng unit_env restore`'s ONE transaction — several sets,
 * a delete, a new variable and rt_probe=NEW together — so every crash point and failure is also proven on a multi-variable
 * image (the old copy or the new one, never a mix). A 5th argument "rebuild" (W846, TASKS #638) writes instead with
 * uenv_setimage(force): the current copy's variables through the terminator and zeros behind it. */
#include "base/base.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "uenv/uenv.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include "uenv/uenv.h"

static int g_armed, g_op, g_die, g_flip, g_failreads, g_fail[2] = { -1, -1 }, g_torn, g_tornf;
static int g_named;                         /* 1 readback, 2 obsolete, 3 die-obsolete */
static bool g_named_done;
static char g_kinds[512];

int inj_open(const char *p, int f, ...);
off_t inj_lseek(int fd, off_t off, int wh);
ssize_t inj_write(int fd, const void *b, size_t n);
long inj_write_all(int fd, const void *b, size_t n);
long inj_pwrite_all(int fd, const void *b, size_t n, s64 off);
long inj_pread_full(int fd, void *b, size_t n, s64 off);
int inj_fsync(int fd);
int inj_ioctl(int fd, int req, ...);

/* returns 1 = fail this op */
static int hit(char kind)
{
	if (!g_armed) return 0;
	g_op++;
	if (g_op < (int)sizeof g_kinds - 1) g_kinds[g_op - 1] = kind;
	if (g_op == g_die) _exit(99);
	if (g_named == 3 && kind == 'o' && !g_named_done) _exit(99);
	if (g_named == 2 && kind == 'o' && !g_named_done) { g_named_done = true; return 1; }
	return g_op == g_fail[0] || g_op == g_fail[1];
}

/* the musl-named ops fail as musl does (-1, errno EIO); the rt composites with their -EIO */ /*@ W833 */
static int eio(void) { errno = EIO; return -1; }
int inj_open(const char *p, int f, ...)
{
	int m = 0;
	if (f & O_CREAT) { va_list ap; va_start(ap, f); m = va_arg(ap, int); va_end(ap); }
	return hit('O') ? eio() : open(p, f, m);
}
off_t inj_lseek(int fd, off_t off, int wh) { return hit('L') ? eio() : lseek(fd, off, wh); }
/* the torn write — part of op g_torn reaches the media, then the power is gone. off < 0: the fd's own offset (write) */ /*@ W1036 */
static void torn(int fd, const u8 *b, size_t n, s64 off, bool nor)
{
	size_t k = g_tornf == 1 ? 1 : g_tornf == 2 ? n / 2 : n - 1;
	if (k > n) k = n;
	if (off < 0) off = lseek(fd, 0, SEEK_CUR);
	if (k) (void)io_pwrite_all(fd, b, k, off);
	if (nor && k < n) {                                  /* the byte at the cut: only some of its bits cleared */
		u8 m;
		if (io_pread_full(fd, &m, 1, off + (s64)k) == 1) {
			m &= (u8)(b[k] | 0x5a);
			(void)io_pwrite_all(fd, &m, 1, off + (s64)k);
		}
	}
	fsync(fd);
	_exit(99);
}
ssize_t inj_write(int fd, const void *b, size_t n)
{
	if (hit(n == 1 ? 'o' : 'w')) return eio();
	if (g_armed && g_op == g_torn && n > 1) torn(fd, b, n, -1, true);
	return write(fd, b, n);
}
long inj_write_all(int fd, const void *b, size_t n)
{
	if (hit('W')) return -EIO;
	if (g_armed && g_op == g_torn) torn(fd, b, n, -1, true);
	return io_write_all(fd, b, n);
}
long inj_pwrite_all(int fd, const void *b, size_t n, s64 off)
{
	if (hit('P')) return -EIO;
	if (g_armed && g_op == g_torn) torn(fd, b, n, off, false);
	return io_pwrite_all(fd, b, n, off);
}
int inj_fsync(int fd) { return hit('F') ? eio() : fsync(fd); }
int inj_ioctl(int fd, int req, ...)
{
	va_list ap;
	va_start(ap, req);
	void *arg = va_arg(ap, void *);
	va_end(ap);
	return hit('I') ? eio() : ioctl(fd, req, arg);
}
long inj_pread_full(int fd, void *b, size_t n, s64 off)
{
	if (hit('p') || (g_failreads && g_op >= g_failreads)) return -EIO;
	long r = io_pread_full(fd, b, n, off);
	bool flip = g_armed && (g_op == g_flip || (g_named == 1 && !g_named_done));
	if (flip && r > 0) {
		((u8 *)b)[r > 100 ? 100 : r - 1] ^= 1;         /* the media is right; this read of it is not */
		g_named_done = true;
	}
	return r;
}

static u8 b0[0x10000], b1[0x10000], bw[0x10000];

static int num(const char *s) { u32 v = 0; return parse_u32_full(s, 10, &v) ? -1 : (int)v; }

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	if (argc < 3) return 2;
	const char *mode = argv[2], *arg = argc > 3 ? argv[3] : "";
	bool inc = argc > 4 && str_eq(argv[4], "inc");
	if (str_eq(mode, "die")) g_die = num(arg);
	else if (str_eq(mode, "flip")) g_flip = num(arg);
	else if (str_eq(mode, "failreads")) g_failreads = num(arg);
	else if (str_eq(mode, "torn")) {                     /*@ W1036: torn K,F */
		char a[32];
		strlcpy(a, arg, sizeof a);
		char *c = strchr(a, ',');
		if (!c) return 2;
		*c = 0;
		g_torn = num(a);
		g_tornf = num(c + 1);
		if (g_torn < 1 || g_tornf < 1 || g_tornf > 3) return 2;
	}
	else if (str_eq(mode, "fail")) {
		char a[32];
		strlcpy(a, arg, sizeof a);
		char *c = strchr(a, ',');
		if (c) { *c = 0; g_fail[1] = num(c + 1); }
		g_fail[0] = num(a);
	} else if (str_eq(mode, "readback")) g_named = 1;
	else if (str_eq(mode, "obsolete")) g_named = 2;
	else if (str_eq(mode, "die-obsolete")) g_named = 3;
	else if (!str_eq(mode, "none") && !str_eq(mode, "count") && !str_eq(mode, "open") && !str_eq(mode, "swap"))
		return 2;
	struct uenv e;
	int r = uenv_open(&e, argv[1], "lock", b0, b1, bw, sizeof b0, UENV_NO_LOCK | (inc ? 0 : UENV_FORCE_BOOLEAN));
	if (str_eq(mode, "open")) {
		dprintf(1, "open rc=%d\n", r);
		if (!r) uenv_close(&e);
		return 0;
	}
	if (r) { dprintf(1, "open rc=%d\n", r); return 1; }
	if (str_eq(mode, "swap")) {
		int sr = rename(arg, "t.bin");
		if (sr < 0) sr = -errno;
		if (sr) { dprintf(1, "swap rename rc=%d\n", sr); return 1; }
	}
	const char *nm[1] = { "rt_probe" }, *vl[1] = { "NEW" };
	static const char *const bn[6] = { "ipaddr", "netmask", "gatewayip", "asc0", "mib_file", "rt_probe" };
	static const char *const bv[6] = { "192.168.1.77", "255.255.0.0", "", "0", "data/x.ini", "NEW" };
	bool batch = argc > 5 && str_eq(argv[5], "batch");
	/* "reset" = the shape of `omng unit_env reset`'s phase-B transaction — the serial set, the A2 image
	 * (~900 characters) replaced, the credentials / anchors / settings / counters / leftovers deleted, the LCT default, the
	 * marker moved to its second stage, all in ONE write (tests/uenv_fault.py BATCH_RESET holds the same values) */ /*@ W844 (TASKS #637) */
	bool reset = argc > 5 && str_eq(argv[5], "reset");
	static char a2new[1000];
	if (reset) {
		u32 k = (u32)snprintf(a2new, sizeof a2new, "begin-base64 644 sfp_a2_info ");
		a2new[k++] = '@';
		for (u32 i = 0; i < 225; i++) memcpy(a2new + k + 4 * i, "QkJC", 4);
		k += 900;
		memcpy(a2new + k, "@====@", 7);
	}
	static const char *const rn[12] = { "nSerial", "sfp_a2_info", "nPassword", "omci_loid", "ipaddr", "netmask", "gatewayip",
					    "nOntVersion", "mib_file", "reboottry", "swlog_0", "pp_reset" };
	const char *rv[12] = { "FAKE00000002", a2new, "", "", "192.168.1.1", "255.255.255.0", "", "", "", "", "", "1:2" };
	/* "rebuild" = `omng unit_env rebuild`'s write — uenv_setimage(force) of the current copy's variables
	 * through the terminator and zeros behind it (the area composed here like ue_rebuild_area; tests/uenv_fault.py computes the
	 * expected NEW area independently), on a start with stale bytes behind the terminator, and on a start whose target copy is
	 * erased and whose current copy is already clean (the rotation's second write: NEW == OLD, forced) */ /*@ W846 (TASKS #638) */
	bool rebuild = argc > 5 && str_eq(argv[5], "rebuild");
	static u8 ra[0x10000];
	u32 rl = e.envsize - 5;
	if (rebuild) {
		const u8 *cur = e.img[e.current] + 5;
		memset(ra, 0, sizeof ra);
		const char *last = NULL;
		for (const char *x = uenv_next(cur, rl, NULL); x; x = uenv_next(cur, rl, x)) last = x;
		u32 used = last ? (u32)(last - (const char *)cur) + (u32)strlen(last) + 2 : 0;
		memcpy(ra, cur, used);
	}
	bool wr = true;
	g_armed = 1;
	r = rebuild ? uenv_setimage(&e, ra, rl, true, &wr)
	    : reset ? uenv_setvars(&e, rn, rv, 12, &wr) : batch ? uenv_setvars(&e, bn, bv, 6, &wr) : uenv_setvars(&e, nm, vl, 1, &wr);
	g_armed = 0;
	uenv_close(&e);
	dprintf(1, "rc=%d written=%d ops=%d kinds=%s current=%d\n", r, wr, g_op, g_kinds, e.current);
	return 0;
}
