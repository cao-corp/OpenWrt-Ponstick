/* SPDX-License-Identifier: GPL-2.0-only */
/*@ envwrite_prog.c — omng_env.c's write sequence (omng_uenv_write: the credential guard, the simulation, the tripwire, the MTD
 * guard, the env-safety verdict and the write — W1363, TASKS #792 X2/X3) run on ONE batch from the command line, inside
 * src/common/envwrite_test.py's chroot (a FILE-backed env opened as a NOR (BOOLEAN-flag) pair, as mtd1 is). Never shipped.
 * Linked with -Wl,--wrap=uenv_set: --corrupt NAME makes every uenv_set the sequence calls ALSO change NAME's first value byte
 * in the image it edits (a simulation that changes a variable outside the batch — what the tripwire exists to stop); the write
 * itself (uenv.c's own uenv_set calls, inside uenv_setvars) is never wrapped. And with -Wl,--wrap=io_write_all (W1368):
 * --fail-write makes every write of a whole env image fail — after the target copy's erase, so a failure that TOUCHED the
 * media (the WRITE step, the one "failed" outcome).
 *   envwrite_prog [--sync] [--pw-clear] [--switch] [--accept-deleted] [--same ci|repl] [--fake-mtd N] [--corrupt NAME]
 *                 [--keep-mac NAME] [--fail-write] NAME=VALUE ...
 *   envwrite_prog --child-guard [--switch] [--accept-deleted]     omng_env.h 7. on /etc/fw_env.config -> "guard=<v> path=<p>"
 *     --sync         open with UENV_SYNC_COPIES (config_onu's co_env_set_sync)
 *     --pw-clear     arm the credential guard's one exception
 *     --switch       the program's MTD switch on (off by default, as in every test build)
 *     --same ci      same(): the stored value equals the new one ignoring case -> equivalent (dropped from the batch)
 *     --same repl    same(): never equivalent; the value written is the stored one + "R" (W862's shape)
 *     --fake-mtd N   after the open, copy N is a CHARACTER device (the MTD guard's input; the write itself refuses it too)
 *     --keep-mac N   keep_mac's bit for the batch key named N (W1368: written only where its stored value is not a MAC)
 * Prints "rc=<n> step=<n> written=<0|1> nb=<n> at=<n> chg=<0/1 per key> var=<name> mtd=<verdict> kept=<hex> out=<outcome>
 * why=<text>". */
#include "omng_env.h"
#include "str/str.h"
#include "uenv/uenv.h"
#include <string.h>
#include <stdio.h>
#include <strings.h>
#include <errno.h>

static const char *g_corrupt;
static char g_repl[OMNG_UENV_WR_MAX + 4][256];

int __real_uenv_set(u8 *data, u32 len, const char *name, const char *value, bool *changed);
int __wrap_uenv_set(u8 *data, u32 len, const char *name, const char *value, bool *changed);
int __wrap_uenv_set(u8 *data, u32 len, const char *name, const char *value, bool *changed)
{
	int r = __real_uenv_set(data, len, name, value, changed);
	if (!r && g_corrupt && !str_eq(name, g_corrupt)) {
		char *v = (char *)uenv_get(data, len, g_corrupt);
		if (v && v[0]) v[0] = v[0] == 'Z' ? 'Y' : 'Z';
	}
	return r;
}

static bool g_fail_write;
long __real_io_write_all(int fd, const void *buf, size_t n);
long __wrap_io_write_all(int fd, const void *buf, size_t n);
long __wrap_io_write_all(int fd, const void *buf, size_t n)
{
	if (g_fail_write && n >= 4096) return -EIO;             /* a whole env image (the protocol's step 2), never a flag byte */
	return __real_io_write_all(fd, buf, n);
}

static int g_same;
static bool same_cb(u32 i, const char *stored, void *ctx, const char **value)
{
	(void)ctx;
	if (g_same == 1) return !strcasecmp(stored, *value);
	snprintf(g_repl[i % (OMNG_UENV_WR_MAX + 4)], sizeof g_repl[0], "%sR", stored);
	*value = g_repl[i % (OMNG_UENV_WR_MAX + 4)];
	return false;
}

int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	static char nb[OMNG_UENV_WR_MAX + 4][64];
	const char *n[OMNG_UENV_WR_MAX + 4], *v[OMNG_UENV_WR_MAX + 4];
	struct omng_uenv_wr w = { .mtd_switch = false };
	u32 k = 0, flags = UENV_FORCE_BOOLEAN;
	int fake = -1;
	const char *keep = NULL;
	bool child_guard = false;
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i], *eq;
		if (str_eq(a, "--sync")) flags |= UENV_SYNC_COPIES;
		else if (str_eq(a, "--child-guard")) child_guard = true;
		else if (str_eq(a, "--fail-write")) g_fail_write = true;
		else if (str_eq(a, "--keep-mac") && i + 1 < argc) keep = argv[++i];
		else if (str_eq(a, "--pw-clear")) w.pw_clear = true;
		else if (str_eq(a, "--switch")) w.mtd_switch = true;
		else if (str_eq(a, "--accept-deleted")) w.accept_deleted = true;
		else if (str_eq(a, "--same") && i + 1 < argc) {
			g_same = str_eq(argv[++i], "ci") ? 1 : 2;
			w.same = same_cb;
		} else if (str_eq(a, "--fake-mtd") && i + 1 < argc) fake = argv[++i][0] - '0';
		else if (str_eq(a, "--corrupt") && i + 1 < argc) g_corrupt = argv[++i];
		else if ((eq = strchr(a, '=')) && k < OMNG_UENV_WR_MAX + 4) {
			size_t l = (size_t)(eq - a) + 1;
			strlcpy(nb[k], a, l < sizeof nb[k] ? l : sizeof nb[k]);
			n[k] = nb[k];
			v[k] = eq + 1;
			k++;
		} else {
			dprintf(2, "envwrite_prog: bad argument '%s'\n", a);
			return 3;
		}
	}
	if (child_guard) {
		char path[96];
		int g = omng_env_child_guard(w.mtd_switch, w.accept_deleted, path, sizeof path);
		dprintf(1, "guard=%d path=%s\n", g, path);
		return 0;
	}
	for (u32 i = 0; keep && i < k; i++) if (str_eq(n[i], keep)) w.keep_mac |= 1u << i;
	struct omng_uenv x = { .mem = NULL };
	int r = omng_uenv_open(&x, NULL, NULL, flags, true, OMNG_UENV_RT_LOCK, "envwrite");
	if (r) {
		dprintf(1, "rc=%d step=open\n", r);
		return 0;
	}
	if (fake >= 0 && (u32)fake < x.e.cfg.ndev) x.e.cfg.dev[fake].is_chr = true;
	r = omng_uenv_write(&x, n, v, k, &w);
	char chg[OMNG_UENV_WR_MAX + 1];
	for (u32 i = 0; i < w.nb && i < OMNG_UENV_WR_MAX; i++) chg[i] = w.chg[i] ? '1' : '0';
	chg[w.nb < OMNG_UENV_WR_MAX ? w.nb : OMNG_UENV_WR_MAX] = 0;
	dprintf(1, "rc=%d step=%d written=%d nb=%u at=%u chg=%s var=%s mtd=%d kept=%x out=%d why=%s\n", r, w.step,
		w.written ? 1 : 0, w.nb, w.at, chg, w.var, w.mtd_verdict, w.kept, omng_uenv_wr_outcome(&w), w.why);
	omng_uenv_release(&x);
	return 0;
}
