/* SPDX-License-Identifier: GPL-2.0-only */
/*@ fakedev_reply.h — TEST ONLY: the reply and forced-error half of tools/vendor_exec_diff/fakedev.c, for OUR side's fake
 * devices (src/ocal/ocal_sim.c, src/optic/optic_sim.c, src/top/top_sim.c) and gpon_boot_xdiff's recorder
 * (tools/gpon_boot_xdiff/gbx_dev.c, W919: it had its own copy of the /fix layout with another missing-file default). One copy,
 * so they cannot drift from each other; fakedev.c (the VENDOR side, freestanding raw syscalls) carries the same rules and is
 * the reference (W843).
 *
 *   fdr_cli(dev, cmd, out, cap): a CLI reply into out (NUL-terminated; the length without the NUL is returned): the text of
 *     /fix/cli/<dev>.<verb>.txt (verb = cmd's first word), else of /fix/cli/default.txt, else "errorcode=-1 " — fakedev.c's
 *     answer to a verb with no fixture. default.txt is the FIXTURE's choice of a catch-all (gpon_boot_xdiff writes
 *     "errorcode=0 "); a fixture without one gets fakedev.c's answer.
 *   fdr_reply(req, p, size, is_read): only for a READ direction (_IOR/_IOWR — an _IOW never gets its buffer written, as the
 *     real driver), `size` bytes into p (any _IOC size: up to 8191):
 *       /fix/ior/<reqhex>.seq — N replies of `size` bytes back to back: the k-th call of `req` in this process gets reply
 *         k mod N (the per-request counter, W835);
 *       else /fix/ior/<reqhex>.bin — the same bytes every call; missing file or past EOF -> zeros.
 *   fdr_force(req, &err): /fix/force/<reqhex> holds "<err>" (every call of `req` fails with x.error = err) or "<err>@<N>"
 *     (only the N-th call of `req`, 0-based, counted from the process start or the last /fix/epoch change — W843). Returns true when this call fails.
 *     It counts EVERY call of `req`, so call it exactly once per typed ioctl, forced or not.
 *   /fix/epoch: whenever its content differs from the last typed call's, both per-request counters start again from 0 —
 *     so one long-lived daemon can run case after case, each "from the start" (W843: the harness bumps it per case).
 *     Call fdr_epoch() once per typed ioctl, before fdr_reply / fdr_force.
 * Per-request tables hold 32 distinct requests (later ones: .seq always reply 0, @N never matches) — as fakedev.c. */
#ifndef FAKEDEV_REPLY_H
#define FAKEDEV_REPLY_H

#include "base/base.h"
#include "str/str.h"
#include "io/io.h"
#include <string.h>

/* every helper is optional for an includer (gbx_dev.c uses no epoch): unused is not an error */
#define FDR_FN static __attribute__((unused))

static u32 fdr_seq_req[32], fdr_seq_cnt[32];
static u32 fdr_call_req[32], fdr_call_cnt[32];
static char fdr_epoch_seen[32];

FDR_FN void fdr_epoch(void)
{
	char e[32];
	long n = io_read_file("/fix/epoch", e, sizeof e - 1);
	if (n < 0) n = 0;
	e[n] = 0;
	if (memcmp(e, fdr_epoch_seen, (u32)n + 1) == 0)
		return;
	memcpy(fdr_epoch_seen, e, (u32)n + 1);
	memset(fdr_seq_req, 0, sizeof fdr_seq_req); memset(fdr_seq_cnt, 0, sizeof fdr_seq_cnt);
	memset(fdr_call_req, 0, sizeof fdr_call_req); memset(fdr_call_cnt, 0, sizeof fdr_call_cnt);
}

/* the k-th call of `req` (0-based), from a 32-slot table; a 33rd distinct request always answers 0 */
FDR_FN u32 fdr_count(u32 *reqs, u32 *cnts, u32 req)
{
	for (int i = 0; i < 32; i++) {
		if (reqs[i] == req) return cnts[i]++;
		if (!reqs[i]) { reqs[i] = req; cnts[i] = 1; return 0; }
	}
	return 0;
}

FDR_FN u32 fdr_cli(const char *dev, const char *cmd, char *out, u32 cap)
{
	char path[160], verb[64];
	strbuf sb;
	u32 v = 0;
	while (cmd && cmd[v] && cmd[v] != ' ' && v < sizeof verb - 1) { verb[v] = cmd[v]; v++; }
	verb[v] = 0;
	sb_init(&sb, path, sizeof path);
	sb_printf(&sb, "/fix/cli/%s.%s.txt", dev, verb);
	long n = io_read_file(path, out, cap - 1);
	if (n < 0) n = io_read_file("/fix/cli/default.txt", out, cap - 1);
	if (n < 0) { n = 13; memcpy(out, "errorcode=-1 ", 14); }
	out[n] = 0;
	return (u32)n;
}

FDR_FN void fdr_reply(u32 req, char *p, u32 size, bool is_read)
{
	if (!p || !size || !is_read)
		return;
	char path[160], buf[8192];
	strbuf sb;
	u32 off = 0;
	sb_init(&sb, path, sizeof path);
	sb_printf(&sb, "/fix/ior/%x.seq", req);
	long n = io_read_file(path, buf, sizeof buf);
	if (n >= (long)size) {
		off = (fdr_count(fdr_seq_req, fdr_seq_cnt, req) % ((u32)n / size)) * size;
	} else {
		sb_init(&sb, path, sizeof path);
		sb_printf(&sb, "/fix/ior/%x.bin", req);
		n = io_read_file(path, buf, sizeof buf);
	}
	if (n < 0) n = 0;
	for (u32 i = 0; i < size; i++)
		p[i] = (off + i < (u32)n) ? buf[off + i] : 0;
}

FDR_FN bool fdr_force(u32 req, s32 *err)
{
	u32 call = fdr_count(fdr_call_req, fdr_call_cnt, req);
	char path[160], fb[32];
	strbuf sb;
	sb_init(&sb, path, sizeof path);
	sb_printf(&sb, "/fix/force/%x", req);
	long n = io_read_file(path, fb, sizeof fb - 1);
	if (n <= 0)
		return false;
	fb[n] = 0;
	int i = 0, neg = 0;
	long e = 0;
	if (fb[0] == '-') { neg = 1; i = 1; }
	while (fb[i] >= '0' && fb[i] <= '9') e = e * 10 + (fb[i++] - '0');
	if (fb[i] == '@') {
		u32 at = 0;
		i++;
		while (fb[i] >= '0' && fb[i] <= '9') at = at * 10 + (u32)(fb[i++] - '0');
		if (at != call)
			return false;
	}
	*err = (s32)(neg ? -e : e);
	return true;
}

#endif
