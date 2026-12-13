/* SPDX-License-Identifier: GPL-2.0-only */
/*@ gd_host.c — the PURE core of `omng goi_decode` on the host (ASan/UBSan), for goi_decode_test.py.
 *   gd_host [--value F] [--cfg F] [--defaults F] [--age F] [--tab N F]... [--proc F] [--rx HEX44] [--source S]
 *   gd_host --conv TEXT CONV NUM DEN     one conversion: prints "<u32> <sat>" (CONV = U S M R RS)
 *   gd_host --norm CFG DEF|- OUT         the P0/P1 normaliser's plan (gd_norm, TASKS #544): prints one JSON line
 *                                        {verdict, why, why_key, added:[[key,val]…], len}; the overlay (if any) -> OUT
 *   [--normaliser]                       (document mode) model optic.sh's normaliser copy
 *   [--record REC SIZE STORE FILE DIR]   (document mode, W1434 ZA) the calibration record REC in that format, as goi_decode
 *                                        hands a record board's to gd_render (source "record": its five files, or the reason)
 * prints the document gd_render produces from exactly those inputs. */
#include <stdio.h>
#include <stdlib.h>
#include "gd.h"
#include "co_goirec.h"
#include "str/str.h"
#include "arena/arena.h"
#include <string.h>

static char pool[16][1 << 20];
static u32 npool;

static char *slurp(const char *p, u32 *len)
{
	FILE *f = fopen(p, "rb");
	if (!f) { fprintf(stderr, "gd_host: cannot open %s\n", p); exit(2); }
	if (npool == 16) { fprintf(stderr, "gd_host: too many files\n"); exit(2); }
	char *b = pool[npool++];
	size_t n = fread(b, 1, (1 << 20) - 1, f);
	fclose(f);
	b[n] = 0;
	*len = (u32)n;
	return b;
}

int main(int argc, char **argv)
{
	if (argc == 3 && !strcmp(argv[1], "--conv-batch")) {        /* lines "TEXT CONV NUM DEN" -> "q sat ok" */
		FILE *f = fopen(argv[2], "r");
		if (!f) return 2;
		char t[256], cv[8];
		unsigned long nu, de;
		while (fscanf(f, "%255s %7s %lu %lu", t, cv, &nu, &de) == 4) {
			struct gd_dec d;
			gd_parse_num(t, &d);
			u8 c = !strcmp(cv, "U") ? GD_C_U : !strcmp(cv, "S") ? GD_C_S : !strcmp(cv, "M") ? GD_C_M :
			       !strcmp(cv, "R") ? GD_C_R : GD_C_RS;
			u32 q;
			bool sat;
			if (!gd_convert(&d, c, (u32)nu, (u32)de, &q, &sat)) printf("fail\n");
			else printf("%u %d %d\n", q, sat, d.ok);
		}
		fclose(f);
		fflush(stdout);
		return 0;
	}
	if (argc == 6 && !strcmp(argv[1], "--conv")) {
		struct gd_dec d;
		gd_parse_num(argv[2], &d);
		u8 c = !strcmp(argv[3], "U") ? GD_C_U : !strcmp(argv[3], "S") ? GD_C_S : !strcmp(argv[3], "M") ? GD_C_M :
		       !strcmp(argv[3], "R") ? GD_C_R : GD_C_RS;
		u32 q;
		bool sat;
		if (!gd_convert(&d, c, (u32)strtoul(argv[4], 0, 0), (u32)strtoul(argv[5], 0, 0), &q, &sat)) { puts("fail"); return 1; }
		printf("%u %d %d\n", q, sat, d.ok);
		return 0;
	}
	if (argc == 5 && !strcmp(argv[1], "--norm")) {
		u32 lc, ld = 0;
		char *c = slurp(argv[2], &lc);
		char *d = strcmp(argv[3], "-") ? slurp(argv[3], &ld) : NULL;
		static char ovl[(1 << 20) + 4096];
		static struct gd_norm p;
		u32 ol = 0;
		gd_norm(c, lc, d, ld, &p, ovl, sizeof ovl, &ol);
		printf("{\"verdict\":\"%s\",\"why\":\"%s\",\"why_key\":\"%s\",\"len\":%u,\"added\":[",
		       p.verdict == GD_NORM_ADD ? "added" : p.verdict == GD_NORM_REFUSED ? "refused" : "nothing", p.why ? p.why : "",
		       p.why_key, ol);
		for (u32 i = 0; i < p.n; i++) printf("%s[\"%s\",\"%s\"]", i ? "," : "", p.key[i], p.val[i]);
		printf("]}\n");
		if (p.verdict == GD_NORM_ADD) {
			FILE *f = fopen(argv[4], "wb");
			if (!f || fwrite(ovl, 1, ol, f) != ol) return 2;
			fclose(f);
		}
		return 0;
	}
	struct gd_in in;
	memset(&in, 0, sizeof in);
	in.source = "file";
	for (int i = 1; i < argc; i++) {
		u32 l;
		if (!strcmp(argv[i], "--value") && i + 1 < argc) {
			char *v = slurp(argv[++i], &l);
			while (l && (v[l - 1] == '\n' || v[l - 1] == '\r')) v[--l] = 0;
			if (!strncmp(v, "goi_config=", 11)) v += 11;
			in.value = v;
			in.value_present = true;
		} else if (!strcmp(argv[i], "--cfg") && i + 1 < argc) { in.cfg_text = slurp(argv[++i], &l); in.cfg_len = l; }
		else if (!strcmp(argv[i], "--defaults") && i + 1 < argc) { in.def_text = slurp(argv[++i], &l); in.def_len = l; in.def_path = "/etc/config/goi_defaults"; }
		else if (!strcmp(argv[i], "--age") && i + 1 < argc) { in.age_text = slurp(argv[++i], &l); in.age_len = l; }
		else if (!strcmp(argv[i], "--proc") && i + 1 < argc) { in.proc_text = slurp(argv[++i], &l); in.proc_len = l; }
		else if (!strcmp(argv[i], "--source") && i + 1 < argc) in.source = argv[++i];
		else if (!strcmp(argv[i], "--normaliser")) in.normaliser = true;
		else if (!strcmp(argv[i], "--record") && i + 5 < argc) {
			static struct co_goirec r;
			static struct co_goi ar;
			static char wb[256];
			strbuf why;
			sb_init(&why, wb, sizeof wb);
			const char *rec = slurp(argv[++i], &l);
			struct co_goirec_fmt f = { (u32)strtoul(argv[i + 1], 0, 0), (u32)strtoul(argv[i + 2], 0, 0),
						   (u32)strtoul(argv[i + 3], 0, 0), argv[i + 4] };
			i += 4;
			in.source = "record";
			if (co_goirec_extract(&r, (const u8 *)rec, l, &f, &why) == CO_GOIREC_OK) {
				for (u32 k = 0; k < CO_GOIREC_NFILES; k++) {
					strlcpy(ar.m[k].name, r.f[k].path, sizeof ar.m[k].name);
					ar.m[k].data = r.f[k].data;
					ar.m[k].size = r.f[k].size;
				}
				ar.n = CO_GOIREC_NFILES;
				in.archive = &ar;
			} else {
				in.record_why = sb_str(&why);
			}
		}
		else if (!strcmp(argv[i], "--tab") && i + 2 < argc) {
			int k = atoi(argv[++i]);
			if (k < 0 || k > 4) return 2;
			in.tab_text[k] = slurp(argv[++i], &l);
			in.tab_len[k] = l;
		} else if (!strcmp(argv[i], "--rx") && i + 1 < argc) {
			const char *h = argv[++i];
			if (strlen(h) != 44) return 2;
			for (int k = 0; k < 22; k++) { unsigned v; sscanf(h + 2 * k, "%2x", &v); in.rx[k] = (u8)v; }
			in.rx_valid = true;
		} else { fprintf(stderr, "gd_host: bad argument %s\n", argv[i]); return 2; }
	}
	static u8 mem[96 * 1024];
	static struct co_goi g;
	static struct gd_tab t;
	static char out[768 * 1024];
	struct arena a;
	arena_init(&a, mem, sizeof mem);
	strbuf sb;
	sb_init(&sb, out, sizeof out);
	if (gd_render(&in, &a, &g, &t, &sb) < 0) { fputs("overflow\n", stderr); return 1; }
	fwrite(sb.buf, 1, sb.len, stdout);
	fflush(stdout);
	return 0;
}
