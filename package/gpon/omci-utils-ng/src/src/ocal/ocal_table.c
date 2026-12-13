/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ocal_table.c — the ocal CSV table verbs (laserref / vapd / factor / temptrans): read, write, init, size, the entry
 * read / write / delete. The tables are CSV files under /etc/optic/ (the calibration's goi_table_*.csv); every verb
 * works on the file, there is no table kept in memory between verbs.
 *
 * DATA (W845: every function below re-decoded from the shipped vendor `ocal`, mips16_dis over
 * unpacked/stock2/rootfs/opt/lantiq/bin/ocal; until W845 only the empty / absent-table answers were reproduced). The
 * vendor carries TWO table layers, and the verbs use both:
 *  - OCAL's OWN layer (@0x405af8..0x4067d4, ocal_table_read / _write): a table DENSE by temperature (one row per Kelvin
 *    from tmin, at most 256, each with a "set" byte), types 3 RSSI_1490_CORR (factor), 6 LASER_REF (ith, se, age),
 *    7 TEMP_EXT_CORR (corrected temperature), 8 VAPD (vref) — ltr / vtr / ttr / ftr, ltw / vtw / ttw / ftw, the table
 *    init of lti / vti / ltei and the entry write of ltew / vtew; its lines go through the gated debug printer (OCAL ERR);
 *  - the GOI ENGINE's layer (@0x40b670 load / @0x40c444 write / @0x40c524 delete — the same code the vendor `optic`
 *    CLI's config_apply carries): a LIST of rows in file order, types 1 VAPD_BD, 3 LASER_REF, 5 RSSI_1490_CORR,
 *    6 TEMP_EXT_CORR — lts / vts / lter / vter / lted / vted; its lines go to STDERR, ungated (og_err, ocal_goi.c), and a
 *    missing file is an EMPTY table ("config table %s not found, using defaults").
 * The two parse the same CSV slightly differently (the comment / blank-line rules, a bad number, a repeated
 * temperature), which is why both are here and neither is the other.
 *
 * Numbers: the CSV cells are read with uClibc sscanf's "%f" (ot_scanf: strtof's syntax, a dangling exponent fails, a
 * line of white space is EOF) and written with uClibc printf's "%.3f" (ot_f3: an exact tie rounds away from zero, where
 * musl rounds it to even — the rule optic_cal.c's optic_cal_fmt_milli3 measured on the same library).
 *
 * ⚠ #FAITHFUL-FIX(ocal table row 256): the vendor's dense table holds 256 rows but its range checks admit 257
 * temperatures (tmax - tmin = 256): the write wrappers then store a 257th row over the request's own range words (and
 * past the 3372-byte allocation for the laser table). Ours holds the 257th row (§G); every other range behaves alike. */
#include "ocal.h"
#include "ocal_usage.h"
#include "str/str.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

/* ================================================================================== numbers in the CSV cells ===== */
static bool ot_ws(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
/* strtof, a NaN keeping the sign its text has (uClibc's; musl's strtof drops it) — as optic_cal.c cal_strtof */
static float ot_strtof(const char *s, char **end)
{
	float v = strtof(s, end);
	const char *p = s;
	while (ot_ws(*p)) p++;
	return v != v ? copysignf(v, *p == '-' ? -1.0f : 1.0f) : v;
}
/* uClibc sscanf(s, "%f;%f[;%f;%f]"): -1 (EOF) when s holds nothing but white space, else the number of fields
 * converted. Each %f skips white space, then reads strtof's syntax — except a dangling exponent ("2e"), which uClibc's
 * scanf has consumed and then FAILS (measured on the same library: cases/optic.py rssi.num_forms); the ';' must follow
 * at once. */
static int ot_scanf(const char *s, int nf, float *f)
{
	const char *p = s;
	while (ot_ws(*p)) p++;
	if (!*p) return -1;
	int c = 0;
	for (;;) {
		while (ot_ws(*s)) s++;
		char *e = 0;
		float v = ot_strtof(s, &e);
		if (!e || e == s || *e == 'e' || *e == 'E') return c;
		f[c++] = v;
		s = e;
		if (c == nf || *s != ';') return c;
		s++;
	}
}
/* uClibc printf's "%.3f": musl's, except an exact tie — the value times 1000 ends in exactly .5 — which uClibc rounds
 * away from zero (7.0625 -> "7.063") and musl to even ("7.062"). v is a float widened, so v * 1000 is exact. */
void oc_f3(char *b, u32 cap, double v)
{
	double x = v * 1000.0;
	if (x == x && fabs(x) < 9e15 && x - floor(x) == 0.5) {
		long long n = (long long)(x < 0 ? x - 0.5 : x + 0.5);
		unsigned long long m = (unsigned long long)(n < 0 ? -n : n);
		snprintf(b, cap, "%s%llu.%03llu", n < 0 ? "-" : "", m / 1000, m % 1000);
		return;
	}
	snprintf(b, cap, "%.3f", v);
}

/* "/etc/optic/" + the first 32 characters of name (every path the vendor builds with strncat(…, 32)) */
static void ot_path(char *p, u32 cap, const char *name) { snprintf(p, cap, "/etc/optic/%.32s", name); }

/* =========================================================================== ocal's own (dense) table layer ===== */
enum { OT_RSSI = 3, OT_LASER = 6, OT_TCORR = 7, OT_VAPD = 8 };
#define OT_ROWS 257                         /*@ the vendor's 256 + the row its range checks admit (#FAITHFUL-FIX) */
struct ot_row { float a, b; u32 age; u16 v; u8 valid; };
struct ot_tab { struct ot_row r[OT_ROWS]; u16 lo, hi; };
/* the write request (the vendor's malloc'd struct: type, name[32], the rows, then A = tmin, B = tmax, C..D = the rows
 * to write) */
struct ot_wr { int type; char name[40]; struct ot_tab t; u16 A, B, C, D; };

static const char *ot_tstr(int type)
{
	return type == OT_RSSI ? "RSSI_1490_CORR" : type == OT_LASER ? "LASER_REF" : type == OT_TCORR ? "TEMP_EXT_CORR" :
	       type == OT_VAPD ? "VAPD" : 0;
}

/*@ @0x405af8: a line of the old file while copying it: a comment ('#' first) is copied (1); a line with no '#' in its
 * first 127 characters is "Read line too long" (-1); before the type line, "Type=" with the table's type is copied and
 * remembered (1), with another type "Table type: <line> expect: <type>" (-1); anything else is data (0). */
static int ot_hdr(const char *line, FILE *out, const char *tstr, int *seen)
{
	size_t n = strcspn(line, "#");
	if (n == 0) { fputs(line, out); return 1; }
	if (n >= 127) { oc_dbg(OC_ERR, "Read line too long\n"); return -1; }
	if (*seen || !strstr(line, "Type=")) return 0;
	if (!strstr(line, tstr)) { oc_dbg(OC_ERR, "Table type: %s expect: %s\n", line, tstr); return -1; }
	fputs(line, out);
	*seen = 1;
	return 1;
}

/*@ @0x405eec: the row at T as CSV text into buf: 0 = not set, > 0 = written, -1 = a type it has no format for */
static int ot_fmt(int type, const struct ot_tab *t, u16 base, u16 T, char *buf, u32 cap)
{
	u16 k = (u16)(T - base);
	const struct ot_row *w = k < OT_ROWS ? &t->r[k] : 0;
	char x[48], y[48];
	switch (type) {
	case OT_RSSI:
	case OT_VAPD:
		if (!w || w->valid != 1) return 0;
		oc_f3(x, sizeof x, (double)w->a);
		return snprintf(buf, cap, "%d;%s\n", T, x);
	case OT_LASER:
		if (!w || w->valid != 1) return 0;
		oc_f3(x, sizeof x, (double)w->a);
		oc_f3(y, sizeof y, (double)w->b);
		return snprintf(buf, cap, "%d;%s;%s;%d\n", T, x, y, (int)w->age);
	case OT_TCORR:
		if (!w || w->valid != 1) return 0;
		return snprintf(buf, cap, "%d;%d\n", T, w->v);
	default:
		oc_dbg(OC_ERR, "Table type %d not supported\n", type);
		return -1;
	}
}

/*@ @0x40600c: copy the old file's leading comment / type lines (up to its first data line, which is dropped with the
 * rest), then write the rows from..to that are set. */
static int ot_copy(FILE *in, FILE *out, const struct ot_tab *t, int type, const char *tstr, u16 from, u16 to, u16 base)
{
	char line[128], buf[128];
	int seen = 0;
	while (fgets(line, sizeof line, in)) {
		int r = ot_hdr(line, out, tstr, &seen);
		if (r == 1) continue;
		if (r != 0) return r;
		break;
	}
	for (u32 T = from; T <= to; T++) {
		int n = ot_fmt(type, t, base, (u16)T, buf, sizeof buf);
		if (n < 0) { oc_dbg(OC_ERR, "Write value to the table FAILED\n"); return -1; }
		if (n > 0) fputs(buf, out);
	}
	return 0;
}

/*@ @0x406090: one data line into the dense table. A range with a 0 end is refused at the first data line ("Invalid
 * temperature range"); a line of white space is skipped; a line that does not convert is reported ("Read problem in")
 * and skipped; a temperature outside tmin..tmax ends the read ("Invalid temperature"). RSSI: a factor <= 0.1 or >= 10
 * is stored as 1.0. Returns 0 / -1. */
static int ot_parse(int type, const char *line, u16 tmin, u16 tmax, struct ot_tab *t)
{
	if (tmin == 0 || tmax == 0) {
		oc_dbg(OC_ERR, "Invalid temperature range: %d < %d\n", tmin, tmax);
		return -1;
	}
	if (!ot_tstr(type)) { oc_dbg(OC_ERR, "Table type %d not supported\n", type); return -1; }
	int nf = type == OT_LASER ? 4 : 2;
	float f[4];
	int r = ot_scanf(line, nf, f);
	if (r == -1) return 0;
	if (r != nf) { oc_dbg(OC_ERR, "Read problem in: %s (%d)\n", line, r); return 0; }
	u16 T = (u16)oc_fixuns((double)f[0]);
	if (T < tmin || tmax < T) {
		oc_dbg(OC_ERR, "Invalid temperature %d < %d < %d\n", tmin, T, tmax);
		return -1;
	}
	if (T < t->lo) t->lo = T;
	if (t->hi < T) t->hi = T;
	struct ot_row *w = &t->r[(u16)(T - tmin)];
	switch (type) {
	case OT_RSSI: {
		float v = f[1];
		if ((double)v <= 0.1 || v >= 10.0f) v = 1.0f;      /* __ledf2((double)v, 0.1) / __gesf2(v, 10.0f) */
		w->a = v;
		break;
	}
	case OT_LASER: w->a = f[1]; w->b = f[2]; w->age = oc_fixuns((double)f[3]); break;
	case OT_TCORR: w->v = (u16)oc_fixuns((double)f[1]); break;
	default: w->a = f[1]; break;
	}
	w->valid = 1;
	return 0;
}

/*@ @0x406260 (ocal_table_read): read /etc/optic/<name> of `type` for tmin..tmax into t. A range of 257 or more
 * temperatures is "Temperature range is too big"; a missing file "Config table %s not found". lo / hi start at tmax /
 * tmin and follow the rows read. A comment ('#' first) is skipped, the rest of a line after '#' is dropped, a line
 * longer than 127 characters ends the read ("Read line too long", -1). Returns 0 / -1. */
static int ot_read(int type, const char *name, u16 tmin, u16 tmax, struct ot_tab *t)
{
	char path[64];
	ot_path(path, sizeof path, name);
	if ((int)tmax - (int)tmin + 1 >= 257) { oc_dbg(OC_ERR, "Temperature range is too big\n"); return -1; }
	FILE *f = fopen(path, "re");
	if (!f) { oc_dbg(OC_ERR, "Config table %s not found\n", path); return -1; }
	const char *tstr = ot_tstr(type);
	int r = 0;
	if (!tstr) {
		oc_dbg(OC_ERR, "Table type %d not supported\n", type);
		r = -1;
	} else {
		t->lo = tmax;
		t->hi = tmin;
		int seen = 0;
		char buf[128], line[128];
		while (fgets(buf, sizeof buf, f)) {
			size_t n = strcspn(buf, "#");
			if (n == 0) continue;
			if (n >= 127) { oc_dbg(OC_ERR, "Read line too long\n"); r = -1; break; }
			memcpy(line, buf, n);
			line[n] = 0;
			if (!seen && strstr(line, "Type=")) {
				if (strstr(line, tstr)) { seen = 1; continue; }
				oc_dbg(OC_ERR, "Table type: %s expect: %s\n", line, tstr);
				r = -1;
				break;
			}
			if ((r = ot_parse(type, line, tmin, tmax, t)) != 0) break;
		}
	}
	fflush(f);
	fclose(f);
	return r;
}

/*@ the LASER_REF write (@0x4066b2..0x40675e): the old file's lines are kept in place — comments and the type line
 * copied, a data line below the first row to write (or once every row is written) copied — and at the first data line
 * whose temperature reaches the next row to write, the rows up to that temperature are written first; that line itself
 * is kept only when its temperature lies above the last row to write (else the new rows replace it). The rows left
 * after the old file's end are written at the end. A data line whose first field is not a temperature >= 1 is "table
 * format corrupted" (-1). */
static int ot_merge(FILE *in, FILE *out, const struct ot_wr *w, const char *tstr)
{
	char buf[128], orig[128], row[128];
	int seen = 0;
	u32 C = w->C;                                         /* the next row to write */
	for (;;) {
		int T;
		bool eof = !fgets(buf, sizeof buf, in);
		if (eof) {
			if (w->D < C) return 0;
			T = w->D;                                     /* the rest, then fgets again (still the end): done */
		} else {
			int r = ot_hdr(buf, out, tstr, &seen);
			if (r == 1) continue;
			if (r != 0) return r;
			strncpy(orig, buf, sizeof orig);
			char *tok = strtok(buf, ";");
			if (!tok || (T = atoi(tok)) < 1) {
				oc_dbg(OC_ERR, "table format corrupted\n");
				return -1;
			}
			if (T < (int)C || w->D < C) { fputs(orig, out); continue; }
		}
		for (; (int)C <= T; C++) {
			int n = ot_fmt(OT_LASER, &w->t, w->A, (u16)C, row, sizeof row);
			if (n < 0) { oc_dbg(OC_ERR, "Write value to the table FAILED\n"); return -1; }
			if (n > 0) fputs(row, out);
		}
		if (!eof && (int)w->D < T) fputs(orig, out);
	}
}

/*@ @0x40649c (ocal_table_write): rewrite /etc/optic/<name> — the old file renamed to temp_<name> and read back, the new
 * one written, temp_<name> removed. LASER_REF merges the rows C..D into the old rows (ot_merge); the others keep only
 * the old file's leading comment / type lines and write the rows C..D (ot_copy). C < A or B < D is "Invalid
 * temperature C - D [A - B]"; a file that cannot be opened is "Config table %s not found". Returns 0 / -1. */
static int ot_write(const struct ot_wr *w)
{
	const char *tstr = ot_tstr(w->type);
	if (!tstr) { oc_dbg(OC_ERR, "Table type %d not supported\n", w->type); return -1; }
	if (w->C < w->A || w->B < w->D) {
		oc_dbg(OC_ERR, "Invalid temperature %d - %d [%d - %d]\n", w->C, w->D, w->A, w->B);
		return -1;
	}
	char work[48], pnew[64], ptmp[64];
	snprintf(work, sizeof work, "temp_%.32s", w->name);
	ot_path(pnew, sizeof pnew, w->name);
	ot_path(ptmp, sizeof ptmp, work);
	rename(pnew, ptmp);
	FILE *in = fopen(ptmp, "re");
	if (!in) { oc_dbg(OC_ERR, "Config table %s not found\n", ptmp); return -1; }
	FILE *out = fopen(pnew, "we");
	if (!out) {
		oc_dbg(OC_ERR, "Config table %s not found\n", pnew);
		fclose(in);
		remove(ptmp);
		return -1;
	}
	int r = w->type == OT_LASER ? ot_merge(in, out, w, tstr) : ot_copy(in, out, &w->t, w->type, tstr, w->C, w->D, w->A);
	fclose(in);
	remove(ptmp);
	fflush(out);
	fclose(out);
	return r;
}

/*@ the table init (@0x407770 LASER_REF by name, @0x407cc4 VAPD): the file renamed to temp_<name> and copied back up to
 * its first data line — the table is emptied, its leading comments and type line kept. A missing file is "Config table
 * /etc/optic/temp_<name> not found" (-1). The type only names what the type line must say. */
static int ot_init(int type, const char *name, const char *tstr)
{
	char work[48], pnew[64], ptmp[64];
	snprintf(work, sizeof work, "temp_%.32s", name);
	ot_path(pnew, sizeof pnew, name);
	ot_path(ptmp, sizeof ptmp, work);
	rename(pnew, ptmp);
	FILE *in = fopen(ptmp, "re");
	if (!in) { oc_dbg(OC_ERR, "Config table %s not found\n", ptmp); return -1; }
	FILE *out = fopen(pnew, "we");
	if (!out) {
		oc_dbg(OC_ERR, "Config table %s not found\n", pnew);
		fclose(in);
		remove(ptmp);
		return -1;
	}
	static struct ot_tab none;
	int r = ot_copy(in, out, &none, type, tstr, 301, 300, 300);      /* rows 301..300: none */
	fclose(in);
	remove(ptmp);
	fflush(out);
	fclose(out);
	return r;
}

/* ====================================================================== the goi engine's (list) table layer ===== */
enum { GT_VAPD = 1, GT_LASER = 3, GT_RSSI = 5, GT_TCORR = 6 };
struct gt_row { u16 T; bool used, valid; float a, b; u32 age; u16 v; };
struct gt_tab { int type; struct gt_row *r; int n, cap; u16 lo, hi; };

static const char *gt_tstr(int type)
{
	static const char *const names[6] = { "VAPD_BD", "", "LASER_REF", "", "RSSI_1490_CORR", "TEMP_EXT_CORR" };
	return (u32)(type - 1) < 6 ? names[type - 1] : "";
}

/*@ @0x40b670: /etc/optic/<name> as a list of rows in file order. A missing file is an EMPTY table, said on stderr
 * ("config table %s not found, using defaults"), and a success. A line whose '#' (or end) comes before its second
 * character is skipped; one longer than 127 characters ends the read ("read line too long"), as does a type line of
 * another type ("table type: %s expect: %s") — both successes with the rows so far. A line of white space is skipped, one
 * that does not convert is reported ("read problem in: %s (%d)") and skipped. Types 2 / 4 keep no row. RSSI: a factor
 * <= 0.1 or >= 10 is 1.0. Returns 0, or -127 (no memory). */
static int gt_load(int type, const char *name, struct gt_tab *t)
{
	t->type = type;
	t->lo = 65535;
	t->hi = 0;
	t->n = 0;
	t->cap = 2;
	t->r = malloc((u32)t->cap * sizeof *t->r);
	if (!t->r) return -127;
	char path[64];
	ot_path(path, sizeof path, name);
	FILE *f = fopen(path, "re");
	if (!f) {
		og_err("config table %s not found, using defaults\n", name);
		return 0;
	}
	const char *tstr = gt_tstr(type);
	int seen = 0;
	char buf[128], line[128];
	while (fgets(buf, sizeof buf, f)) {
		size_t n = strcspn(buf, "#");
		if (n < 2) continue;
		if (n >= 127) { og_err("read line too long\n"); break; }
		memcpy(line, buf, n);
		line[n] = 0;
		if (!seen && strstr(line, "Type=")) {
			if (strstr(line, tstr)) { seen = 1; continue; }
			og_err("table type: %s expect: %s\n", line, tstr);
			break;
		}
		if (t->n == t->cap - 1) {
			struct gt_row *p = realloc(t->r, (u32)t->cap * 2 * sizeof *t->r);
			if (!p) { fclose(f); return -127; }
			t->r = p;
			t->cap *= 2;
		}
		if (type != GT_VAPD && type != GT_LASER && type != GT_RSSI && type != GT_TCORR) continue;
		int nf = type == GT_LASER ? 4 : 2;
		float v[4];
		int r = ot_scanf(line, nf, v);
		if (r == -1) continue;
		if (r != nf) { og_err("read problem in: %s (%d)\n", line, r); continue; }
		struct gt_row *w = &t->r[t->n];
		memset(w, 0, sizeof *w);
		w->T = (u16)oc_fixuns((double)v[0]);
		w->used = w->valid = true;
		if (type == GT_LASER) {
			w->a = v[1];
			w->b = v[2];
			w->age = oc_fixuns((double)v[3]);
		} else if (type == GT_RSSI) {
			w->a = ((double)v[1] <= 0.1 || v[1] >= 10.0f) ? 1.0f : v[1];
		} else if (type == GT_TCORR) {
			w->v = (u16)oc_fixuns((double)v[1]);
		} else {
			w->a = v[1];
		}
		if (w->T < t->lo) t->lo = w->T;
		if (t->hi < w->T) t->hi = w->T;
		t->n++;
	}
	fclose(f);
	return 0;
}
static void gt_free(struct gt_tab *t) { free(t->r); t->r = 0; t->n = t->cap = 0; }
/*@ @0x40c524: every row at T is no longer written */
static void gt_delete(struct gt_tab *t, u16 T)
{
	for (int i = 0; i < t->n; i++)
		if (t->r[i].T == T) t->r[i].used = false;
}
/*@ @0x40ad28: one row; -1 for a row that is not set or a type it has no format for */
static int gt_print(FILE *f, int type, const struct gt_row *w)
{
	char x[48], y[48];
	if (!w->valid) return -1;
	switch (type) {
	case GT_VAPD:
	case GT_RSSI:
		oc_f3(x, sizeof x, (double)w->a);
		fprintf(f, "%d;%s\n", w->T, x);
		return 0;
	case GT_LASER:
		oc_f3(x, sizeof x, (double)w->a);
		oc_f3(y, sizeof y, (double)w->b);
		fprintf(f, "%d;%s;%s;%u\n", w->T, x, y, w->age);
		return 0;
	case GT_TCORR:
		fprintf(f, "%d;%d\n", w->T, w->v);
		return 0;
	default:
		return -1;
	}
}
/*@ @0x40c444: the type line, then every row still written, in list order. A file that cannot be opened: -1. */
static int gt_write(const char *name, const struct gt_tab *t)
{
	char path[64];
	ot_path(path, sizeof path, name);
	FILE *f = fopen(path, "we");
	if (!f) return -1;
	const char *hfmt = t->type == GT_VAPD ? "Type=%s;;\n" : t->type == GT_LASER ? "Type=%s;;;\n" :
	                   (t->type == GT_RSSI || t->type == GT_TCORR) ? "Type=%s;\n" : 0;
	if (!hfmt) {
		fclose(f);
		og_err("table header write error %d\n", -1);
		return -1;
	}
	fprintf(f, hfmt, gt_tstr(t->type));
	for (int i = 0; i < t->n; i++) {
		if (!t->r[i].used) continue;
		int e = gt_print(f, t->type, &t->r[i]);
		if (e) og_err("table entry write error %d\n", e);
	}
	fclose(f);
	return 0;
}

#define P_LASER      "goi_table_laser_ref.csv"
#define P_LASER_BASE "goi_table_laser_ref_base.csv"
#define P_VAPD       "goi_table_vapd_bd.csv"

/* ============================================================================================ the verbs ===== */
/*@ laserref_table_size / vapd_table_size (@0x407c84 / @0x4080d8): the goi engine's row count. A failed load leaves the
 * vendor's size unwritten (stack); ours reports 0 (§G, ocal error-path uninit fields). */
int h_lts(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_LTS, o)) return 0;
	struct gt_tab t;
	int e = gt_load(GT_LASER, P_LASER, &t) ? -1 : 0;
	oc_err(o, e); oc_u(o, "size", e ? 0u : (u32)t.n); oc_end(o);
	gt_free(&t);
	return 0;
}
int h_vts(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_VTS, o)) return 0;
	struct gt_tab t;
	int e = gt_load(GT_VAPD, P_VAPD, &t) ? -1 : 0;
	oc_err(o, e); oc_u(o, "size", e ? 0u : (u32)t.n); oc_end(o);
	gt_free(&t);
	return 0;
}

/*@ laserref_table_init(type, name) (@0x403f10 -> @0x407770): empty /etc/optic/<name> (ot_init, LASER_REF type line). */
int h_lti(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_LTI, o)) return 0;
	unsigned int type; char name[128];
	if (oc_sscanf(a, "%u %127s", &type, name) != 2) { sb_puts(o, U_LTI); return 0; }
	oc_err(o, ot_init((int)type, name, "LASER_REF")); oc_end(o); return 0;
}
/*@ vapd_table_init (@0x407cc4): the same on goi_table_vapd_bd.csv, type 8, "VAPD". */
int h_vti(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_VTI, o)) return 0;
	oc_err(o, ot_init(OT_VAPD, P_VAPD, "VAPD")); oc_end(o); return 0;
}
/*@ laserref_table_entry_init (@0x4078a4): the init of goi_table_laser_ref_base.csv, then — only if it succeeded — of
 * goi_table_laser_ref.csv (type 6). */
int h_ltei(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_LTEI, o)) return 0;
	int r = ot_init(OT_LASER, P_LASER_BASE, "LASER_REF");
	if (r == 0) r = ot_init(OT_LASER, P_LASER, "LASER_REF");
	oc_err(o, r); oc_end(o); return 0;
}

/*@ the entry write (@0x4078dc laserref / @0x407e1c vapd): the range ranges.TableTemp_ExtCorr_Min / _Max ("%hu") from
 * the goi config (cfg_value_get, which reports its own failure; the vendor's default-value fallback has no default
 * here, so a failure ends the verb with that code); the table read (laserref: goi_table_laser_ref_base.csv, type 6;
 * vapd: goi_table_vapd_bd.csv, type 8 — a failure is "Laser reference table read FAILED", -1); the new entry at T (T
 * outside the range: -1, no line; T - min >= 256: -22); then the table written over the rows it now has (lo..hi) —
 * laserref into _base.csv and then goi_table_laser_ref.csv (the verb answers the second write's code), vapd into its
 * one file. */
static int ot_entry_range(u16 *mn, u16 *mx)
{
	int r = oc_cfg_value_get("ranges.TableTemp_ExtCorr_Min", "%hu", mn);
	if (r == 0) r = oc_cfg_value_get("ranges.TableTemp_ExtCorr_Max", "%hu", mx);
	return r;
}
static int ot_entry_write(int type, u16 T, const struct ot_row *row)
{
	u16 mn = 0, mx = 0;
	int r = ot_entry_range(&mn, &mx);
	if (r != 0) return r;
	struct ot_wr *w = calloc(1, sizeof *w);
	if (!w) return -1;
	r = ot_read(type, type == OT_LASER ? P_LASER_BASE : P_VAPD, mn, mx, &w->t);
	if (r != 0) {
		oc_dbg(OC_ERR, "Laser reference table read FAILED\n");
		r = -1;
	} else if (T < mn || mx < T) {
		r = -1;
	} else if ((u16)(T - mn) >= 256) {
		r = -22;
	} else {
		if (T < w->t.lo) w->t.lo = T;
		if (w->t.hi < T) w->t.hi = T;
		w->t.r[T - mn] = *row;
		w->t.r[T - mn].valid = 1;
		w->type = type;
		strcpy(w->name, type == OT_LASER ? P_LASER_BASE : P_VAPD);
		w->A = mn;
		w->B = mx;
		w->C = w->t.lo;
		w->D = w->t.hi;
		r = ot_write(w);
		if (type == OT_LASER) {
			strcpy(w->name, P_LASER);
			r = ot_write(w);
		}
	}
	free(w);
	return r;
}
int h_ltew(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_LTEW, o)) return 0;
	unsigned short temp; float ith, se; unsigned int age;
	if (oc_sscanf(a, "%hu %f %f %u", &temp, &ith, &se, &age) != 4) { sb_puts(o, U_LTEW); return 0; }
	struct ot_row row = { ith, se, age, 0, 1 };
	oc_err(o, ot_entry_write(OT_LASER, temp, &row)); oc_end(o); return 0;
}
int h_vtew(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_VTEW, o)) return 0;
	unsigned short temp; float vref;
	if (oc_sscanf(a, "%hu %f", &temp, &vref) != 2) { sb_puts(o, U_VTEW); return 0; }
	struct ot_row row = { vref, 0.0f, 0, 0, 1 };
	oc_err(o, ot_entry_write(OT_VAPD, temp, &row)); oc_end(o); return 0;
}

/*@ the entry read (@0x407b48 laserref / @0x408020 vapd): row `index` of the goi engine's list (file order). A failed
 * load or an index outside the list leaves the vendor's fields unwritten (its reply shows stale stack); ours reports
 * 0 (§G, ocal error-path uninit fields). */
int h_lter(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_LTER, o)) return 0;
	unsigned int idx;
	if (oc_sscanf(a, "%u", &idx) != 1) { sb_puts(o, U_LTER); return 0; }
	struct gt_tab t;
	struct gt_row w = { 0 };
	int e = -1;
	if (gt_load(GT_LASER, P_LASER, &t) == 0 && (s32)idx >= 0 && (s32)idx < t.n) { w = t.r[idx]; e = 0; }
	gt_free(&t);
	oc_err(o, e); oc_u(o, "temp", w.T); ocf_f(o, "ith", (double)w.a); ocf_f(o, "se", (double)w.b); oc_u(o, "age", w.age);
	oc_end(o); return 0;
}
int h_vter(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_VTER, o)) return 0;
	unsigned int idx;
	if (oc_sscanf(a, "%u", &idx) != 1) { sb_puts(o, U_VTER); return 0; }
	struct gt_tab t;
	struct gt_row w = { 0 };
	int e = -1;
	if (gt_load(GT_VAPD, P_VAPD, &t) == 0 && (s32)idx >= 0 && (s32)idx < t.n) { w = t.r[idx]; e = 0; }
	gt_free(&t);
	oc_err(o, e); oc_u(o, "temp", w.T); ocf_f(o, "vref", (double)w.a); oc_end(o); return 0;
}

/*@ the entry delete (@0x407be0 laserref / @0x408094 vapd): every row at T is dropped and the file rewritten (the goi
 * engine's write: the type line + the rows left). laserref does it to goi_table_laser_ref.csv AND _base.csv — a failed
 * load is "ocal_laserref_table_entry_delete:3017 Laser Ref table read failed" / ":3022 Laser Ref Base table read failed"
 * (no newline, the vendor's text) — and answers the _base.csv write. 0 / -1. */
int h_lted(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_LTED, o)) return 0;
	unsigned short temp;
	if (oc_sscanf(a, "%hu", &temp) != 1) { sb_puts(o, U_LTED); return 0; }
	struct gt_tab ta = { 0 }, tb = { 0 };
	int r;
	if ((r = gt_load(GT_LASER, P_LASER, &ta)) != 0) {
		oc_dbg(OC_ERR, "%s:%d %s", "ocal_laserref_table_entry_delete", 3017, "Laser Ref table read failed");
	} else if ((r = gt_load(GT_LASER, P_LASER_BASE, &tb)) != 0) {
		oc_dbg(OC_ERR, "%s:%d %s", "ocal_laserref_table_entry_delete", 3022, "Laser Ref Base table read failed");
	} else {
		gt_delete(&ta, temp);
		gt_delete(&tb, temp);
		(void)gt_write(P_LASER, &ta);
		r = gt_write(P_LASER_BASE, &tb);
	}
	gt_free(&ta);
	gt_free(&tb);
	oc_err(o, r ? -1 : 0); oc_end(o); return 0;
}
int h_vted(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_VTED, o)) return 0;
	unsigned short temp;
	if (oc_sscanf(a, "%hu", &temp) != 1) { sb_puts(o, U_VTED); return 0; }
	struct gt_tab t = { 0 };
	int r = gt_load(GT_VAPD, P_VAPD, &t);
	if (r == 0) {
		gt_delete(&t, temp);
		r = gt_write(P_VAPD, &t);
	}
	gt_free(&t);
	oc_err(o, r ? -1 : 0); oc_end(o); return 0;
}

/*@ the table read verbs (wrappers @0x405224 ltr type 6 / @0x404cb8 vtr 8 / @0x404f70 ttr 7 / @0x40553c ftr, whose type
 * must be 3): ocal_table_read over tmin..tmax, then "errorcode=%d low_temp=%hu high_temp=%hu nFormat=(…) nData=\"" and
 * the rows from low to high that are set, "(%hu,…)" each, one space between them, then "\"\n". A failed read before the
 * range is set leaves low / high 0. The name is the whole token (lib_cli's %s), of which the path keeps 32 characters. */
static void ot_read_verb(strbuf *o, int type, const char *nformat, const char *name, u16 mn, u16 mx)
{
	struct ot_tab *t = calloc(1, sizeof *t);
	if (!t) { sb_puts(o, "errorcode=-1\n"); return; }
	int e = ot_read(type, name, mn, mx, t);
	sb_printf(o, "errorcode=%d low_temp=%u high_temp=%u nFormat=%s nData=\"", e, t->lo, t->hi, nformat);
	bool first = true;
	for (int T = t->lo; T <= t->hi; T++) {
		u32 k = (u32)(T - mn);
		if (k >= 256 || !t->r[k].valid) continue;
		if (!first) sb_puts(o, " ");
		first = false;
		const struct ot_row *w = &t->r[k];
		if (type == OT_LASER) sb_printf(o, "(%u,%f,%f,%u)", (u16)T, (double)w->a, (double)w->b, w->age);
		else if (type == OT_TCORR) sb_printf(o, "(%u,%u)", (u16)T, w->v);
		else sb_printf(o, "(%u,%f)", (u16)T, (double)w->a);
	}
	sb_puts(o, "\"\n");
	free(t);
}
int h_ltr(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_LTR, o)) return 0;
	char name[128]; unsigned short mn, mx;
	if (oc_sscanf(a, "%127s %hu %hu", name, &mn, &mx) != 3) { sb_puts(o, U_LTR); return 0; }
	ot_read_verb(o, OT_LASER, "(temp,ith,se,age)", name, mn, mx); return 0;
}
int h_vtr(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_VTR, o)) return 0;
	char name[128]; unsigned short mn, mx;
	if (oc_sscanf(a, "%127s %hu %hu", name, &mn, &mx) != 3) { sb_puts(o, U_VTR); return 0; }
	ot_read_verb(o, OT_VAPD, "(temp,vref)", name, mn, mx); return 0;
}
int h_ttr(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_TTR, o)) return 0;
	char name[128]; unsigned short mn, mx;
	if (oc_sscanf(a, "%127s %hu %hu", name, &mn, &mx) != 3) { sb_puts(o, U_TTR); return 0; }
	ot_read_verb(o, OT_TCORR, "(temp,temp_corr)", name, mn, mx); return 0;
}
int h_ftr(int fd, const char *a, strbuf *o)
{
	(void)fd;
	if (oc_help(a, U_FTR, o)) return 0;
	unsigned int type; char name[128]; unsigned short mn, mx;
	if (oc_sscanf(a, "%u %127s %hu %hu", &type, name, &mn, &mx) != 4 || type != OT_RSSI) { sb_puts(o, U_FTR); return 0; }
	ot_read_verb(o, OT_RSSI, "(temp,corr_factor)", name, mn, mx); return 0;
}

/*@ the table write verbs (wrappers @0x405090 ltw / @0x404b3c vtw / @0x404df4 ttw / @0x4053a0 ftw): the vendor scans the
 * argument with libc sscanf, field by field with "%n": [ftw: "%d" the type, which must be 3] "%32s" the name, four
 * "%hu" — tmin, tmax, the first and the last temperature to write — then one row per temperature, first to last:
 * laserref "%f %f %u %d" (ith, se, age, set), vapd / factor "%f %d" (value, set), temptrans "%hu %d" (corrected
 * temperature, set); a field that hits the end of the text (EOF) prints the usage. A range of 257 or more
 * temperatures, a first below tmin or a last above tmax answers "errorcode=-1"; else ocal_table_write's code —
 * "errorcode=%d\n" (no space before the newline, the vendor's format).
 * OURS REFUSES A FIELD THAT DOES NOT CONVERT (W1448 part USR, OPT-08; DEVIATIONS §G, the ocal entry): with the vendor's
 * test (EOF only) a token that is no number converts nothing, "%n" is never reached, and the cursor advances by the PREVIOUS
 * field's length — past the end of the argument when it was the last — so later rows were read from bytes that are not the
 * command and could be written, marked valid, into the calibration table's file. Every field converts or the usage is
 * printed and nothing is written. */
static int ot_write_verb(strbuf *o, const char *a, int type, const char *usage)
{
	struct ot_wr *w = calloc(1, sizeof *w);
	if (!w) { sb_puts(o, "errorcode=-1\n"); return 0; }
	const char *s = a;
	int n = 0;
	if (type == OT_RSSI) {                                   /* ftw */
		n = 0;
		if (sscanf(s, "%d %n", &w->type, &n) != 1 || !n || w->type != OT_RSSI) goto usage;
		s += n;
	} else {
		w->type = type;
	}
	n = 0;
	if (sscanf(s, "%32s %n", w->name, &n) != 1 || !n) goto usage;
	s += n;
	u16 *rng[4] = { &w->A, &w->B, &w->C, &w->D };
	for (int i = 0; i < 4; i++) {
		n = 0;
		if (sscanf(s, "%hu %n", rng[i], &n) != 1 || !n) goto usage;
		s += n;
	}
	if ((int)w->B - (int)w->A >= 257 || w->C < w->A || w->B < w->D) {
		free(w);
		sb_puts(o, "errorcode=-1\n");
		return 0;
	}
	for (u32 T = w->C; T <= w->D; T++) {
		struct ot_row *r = &w->t.r[(u16)(T - w->A)];
		int set = 0, got, want = type == OT_LASER ? 4 : 2;
		n = 0;
		if (type == OT_LASER) got = sscanf(s, "%f %f %u %d %n", &r->a, &r->b, &r->age, &set, &n);
		else if (type == OT_TCORR) got = sscanf(s, "%hu %d %n", &r->v, &set, &n);
		else got = sscanf(s, "%f %d %n", &r->a, &set, &n);
		if (got != want || !n) goto usage;   /* (a row is whole or the command is refused: see the note above the function) */
		s += n;
		r->valid = set != 0;
	}
	int e = ot_write(w);
	free(w);
	sb_printf(o, "errorcode=%d\n", e);
	return 0;
usage:
	free(w);
	sb_puts(o, usage);
	return 0;
}
int h_ltw(int fd, const char *a, strbuf *o) { (void)fd; if (oc_help(a, U_LTW, o)) return 0; return ot_write_verb(o, a, OT_LASER, U_LTW); }
int h_vtw(int fd, const char *a, strbuf *o) { (void)fd; if (oc_help(a, U_VTW, o)) return 0; return ot_write_verb(o, a, OT_VAPD, U_VTW); }
int h_ttw(int fd, const char *a, strbuf *o) { (void)fd; if (oc_help(a, U_TTW, o)) return 0; return ot_write_verb(o, a, OT_TCORR, U_TTW); }
int h_ftw(int fd, const char *a, strbuf *o) { (void)fd; if (oc_help(a, U_FTW, o)) return 0; return ot_write_verb(o, a, OT_RSSI, U_FTW); }
