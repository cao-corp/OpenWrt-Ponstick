/* SPDX-License-Identifier: GPL-2.0-only */
/*@ fp_cli.c — OUR side of the floating-point differential (test/fp_diff.py): the fp_proto.h protocol answered by omng's float
 * as sfp_i2c uses it (sfp_flt.h, TASKS #617) — plain C float/double compiled with omng's flags, so every operation is a
 * call into the SAME static libgcc soft-float and musl log10 / snprintf / strtod omng links. MIPS only (a host build would test
 * glibc and the x86 FPU, which omng never runs on).
 * Ours-only requests (the oracle has no counterpart; fp_diff.py pairs each with the oracle's answer to the stock expression):
 *   "tfmt <u16>"  sfp_fmt_tval(0, raw)  = -t's "% 3.2f" temperature     vs  fmt 0 of (double)((s16)raw * 2^-8f)
 *   "vfmt <u16>"  sfp_fmt_tval(1, raw)  = -t's "% 3.4f" Vcc / mW         vs  fmt 1 of (double)(raw / 10000.0f)
 *   "bfmt <u16>"  sfp_fmt_tval(2, raw)  = -t's "% 3.4f" bias             vs  fmt 1 of (double)(raw / 500.0f)
 *   "dbm <u16>"   sfp_fmt_dbm(raw)      = -t's / the status dBm "%.2f"   vs  stock's whole chain, run in the oracle
 *   "slope <s>"   (float)sfp_strtod(s), "%f" = the daemon's start line  vs  strtod -> d2f -> f2d -> fmt 3 in the oracle
 *   "ddmt <raw> <slope bits> <offset bits>" · "ddmv <raw>" · "ddmb <bias>" · "ddmp <slope> <bias> <mod> <thr>" · "ddmr <rssi>"
 *                 sfp_flt.h's DDM word formulas (4 hex digits)  vs  the same libgcc_s operation chain, run in the oracle */
#include "fp_proto.h"
#include "sfp_flt.h"
#include "sfp_img.h"
#include "base/base.h"
#include <unistd.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#define READ(b, n) read(0, b, n)
#define WRITE(b, n) write(1, b, n)
int main(int argc, char **argv, char **envp);

union F { float f; u32 u; };
union D { double d; u64 u; };
static char ob[512];

/* "<name> <hex> [<hex> ...]": the hex arguments after the name, or -1 when the line does not start with name */
static int hexargs(const char *line, const char *name, u32 *v, int max)
{
	int i = 0, n = 0;
	while (name[i] && line[i] == name[i]) i++;
	if (name[i]) return -1;
	for (const char *s = line + i; *s && n < max; ) {
		while (*s == ' ') s++;
		if (!*s) break;
		u32 x = 0;
		for (; *s && *s != ' '; s++) x = x * 16 + (u32)(*s >= 'a' ? *s - 'a' + 10 : *s - '0');
		v[n++] = x;
	}
	return n;
}

/* the ours-only requests: "<name> <hex>" -> the formatter's text + '|'; "slope <text>" -> "<float bits> <text>|";
 * "ddm{t,v,b,p,r} <hex>..." -> the DDM word of sfp_flt.h's formula as 4 hex digits */
static int ours_only(const char *line)
{
	static const char *const nm[4] = { "tfmt ", "vfmt ", "bfmt ", "dbm " };
	u32 v[4];
	union F fs, fo;
	int w = -1;
	if (hexargs(line, "ddmt ", v, 3) == 3) { fs.u = v[1]; fo.u = v[2]; w = sfp_ddm_temp((u16)v[0], fs.f, fo.f); }
	else if (hexargs(line, "ddmv ", v, 1) == 1) w = sfp_ddm_vcc((u16)v[0]);
	else if (hexargs(line, "ddmb ", v, 1) == 1) w = sfp_ddm_bias(v[0]);
	else if (hexargs(line, "ddmp ", v, 4) == 4) w = sfp_ddm_txp(v[0], v[1], v[2], v[3]);
	else if (hexargs(line, "ddmr ", v, 1) == 1) w = sfp_ddm_rx(v[0]);
	if (w >= 0) return fp_hex(ob, (unsigned)w, 4);
	if (line[0] == 's' && line[1] == 'l' && line[2] == 'o' && line[3] == 'p' && line[4] == 'e' && line[5] == ' ') {
		union F f;
		f.f = (float)sfp_strtod(line + 6, 0);                    /* = sfp_daemon.c's temp_slope / temp_offset */
		int n = snprintf(ob, sizeof ob - 2, "%08x %f", (unsigned)f.u, (double)f.f);
		if (n > (int)sizeof ob - 3) n = sizeof ob - 3;
		ob[n] = '|'; ob[n + 1] = '\n'; ob[n + 2] = 0;
		return n + 2;
	}
	for (int k = 0; k < 4; k++) {
		if (hexargs(line, nm[k], v, 1) != 1) continue;
		int n;
		if (k < 3) n = sfp_fmt_tval(ob, sizeof ob - 2, k, (u16)v[0]);
		else { sfp_fmt_dbm(ob, sizeof ob - 2, (u16)v[0]); n = 0; while (ob[n]) n++; }
		ob[n] = '|'; ob[n + 1] = '\n'; ob[n + 2] = 0;
		return n + 2;
	}
	return -1;
}

static int handle(const char *line)
{
	int n = ours_only(line);
	if (n >= 0) return n;
	struct fp_req r;
	if (fp_parse(line, &r)) { ob[0] = '?'; ob[1] = '\n'; return 2; }
	union F a, b, x; union D c, d, y;
	a.u = (u32)r.a; b.u = (u32)r.b; c.u = r.a; d.u = r.b;
	switch (r.op) {
	case OP_SADD: x.f = a.f + b.f; return fp_hex32(ob, x.u);
	case OP_SSUB: x.f = a.f - b.f; return fp_hex32(ob, x.u);
	case OP_SMUL: x.f = a.f * b.f; return fp_hex32(ob, x.u);
	case OP_SDIV: x.f = a.f / b.f; return fp_hex32(ob, x.u);
	case OP_DADD: y.d = c.d + d.d; return fp_hex64(ob, y.u);
	case OP_DSUB: y.d = c.d - d.d; return fp_hex64(ob, y.u);
	case OP_DMUL: y.d = c.d * d.d; return fp_hex64(ob, y.u);
	case OP_DDIV: y.d = c.d / d.d; return fp_hex64(ob, y.u);
	case OP_I2F: x.f = (float)(s32)a.u; return fp_hex32(ob, x.u);
	case OP_U2F: x.f = (float)a.u; return fp_hex32(ob, x.u);
	case OP_I2D: y.d = (double)(s32)a.u; return fp_hex64(ob, y.u);
	case OP_U2D: y.d = (double)a.u; return fp_hex64(ob, y.u);
	case OP_F2U: return fp_hex32(ob, sfp_f2u(a.f));                 /* sfp_i2c's saturating conversion (sfp_flt.h) */
	case OP_D2U: return fp_hex32(ob, sfp_d2u(c.d));
	case OP_F2D: y.d = (double)a.f; return fp_hex64(ob, y.u);
	case OP_D2F: x.f = (float)c.d; return fp_hex32(ob, x.u);
	case OP_LOG: y.d = log10(c.d); return fp_hex64(ob, y.u);
	case OP_FMT: { int k = snprintf(ob, sizeof ob - 2, fp_formats[r.b], c.d); if (k > (int)sizeof ob - 3) k = sizeof ob - 3;
		ob[k] = '|'; ob[k + 1] = '\n'; ob[k + 2] = 0; return k + 2; }
	case OP_STRTOD: { char *e; y.d = sfp_strtod(r.str, &e); int k = fp_hex64(ob, y.u); ob[k - 1] = ' ';
		return k + snprintf(ob + k, sizeof ob - (unsigned)k, "%d\n", (int)(e - r.str)); }
	/* f2i / d2i: no sfp_i2c call site converts float to SIGNED (the C cast is undefined out of range) — fp_diff.py no
	 * longer sends them */
	}
	ob[0] = '?'; ob[1] = '\n'; return 2;
}

int main(int argc, char **argv, char **envp)
{
	(void)argc; (void)argv; (void)envp;
	static char buf[65536], line[512]; int bl = 0, bp = 0;
	for (;;) {
		int ll = 0;
		for (;;) { if (bp == bl) { long r = READ(buf, sizeof buf); if (r <= 0) return 0; bl = (int)r; bp = 0; }
			char ch = buf[bp++]; if (ch == '\n') break; if (ll < 511) line[ll++] = ch; }
		line[ll] = 0;
		int n = handle(line);
		WRITE(ob, (unsigned long)n);
	}
}
