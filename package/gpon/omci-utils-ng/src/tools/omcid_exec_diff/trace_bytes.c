/* SPDX-License-Identifier: GPL-2.0-only */
/* trace_bytes.c — TASKS #375 harness phase 3: the recording's OWN two directions, as a host helper of omcid_exec_diff.py.
 *
 *   trace_bytes parse  <recording>   every record of an omci_trace dump (text, also as pon_watch / tester_report.py scrubbed
 *                                    it, or --raw) through src/trace/rec_parse.c's rp_parse — the tested text -> bytes path
 *                                    (src/trace/test/rec_parse_test.c proves it SOUND against the real renderers) —
 *                                    printed one record per line:  seq dir flags len line clock <msg hex96> <known hex96>
 *                                    (known: per BIT, 1 = the text fixes it).
 *   trace_bytes render [--mask]      stdin: lines "seq clock dir len flags <hex96>"; stdout: each record rendered by the REAL
 *                                    decoder (src/trace/trace_dec.c trc_prepare [+ trc_mask] + trc_text), the records
 *                                    separated by a line "@@". The encoder's round trip: decoder(encoder(line)) == line.
 * Both read src/ READ-ONLY (compiled, never edited). rc 0, 1 = a read error, 2 = usage. Host build (gcc), no MIPS. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rec_parse.h"
#include "trace_dec.h"
#include "str/str.h"
#include <unistd.h>

static struct rp_rec recs[65536];

static int do_parse(const char *path)
{
	FILE *f = fopen(path, "rb");
	char *buf;
	long n;
	u32 lines = 0, unparsed = 0, vbad = 0;
	const char *fmt = NULL;
	s32 k;
	if (!f) { perror(path); return 1; }
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	buf = malloc((size_t)n + 1);
	if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) { fclose(f); return 1; }
	fclose(f);
	k = rp_parse(buf, (u32)n, recs, (u32)(sizeof recs / sizeof recs[0]), &lines, &unparsed, &vbad, &fmt);
	printf("# records %d lines %u unparsed %u values_unparsed %u format %s\n", (int)k, lines, unparsed, vbad, fmt ? fmt : "none");
	for (s32 i = 0; i < k; i++) {
		const struct rp_rec *r = &recs[i];
		printf("%u %u %u %u %u %u ", r->seq, r->dir, r->flags, r->len, r->line, r->clock_s);
		for (u32 j = 0; j < RP_MSG; j++) printf("%02x", r->msg[j]);
		putchar(' ');
		for (u32 j = 0; j < RP_MSG; j++) printf("%02x", r->known[j]);
		putchar('\n');
	}
	free(buf);
	return 0;
}

static int hexd(int c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return -1;
}

static int do_render(int mask)
{
	char line[512];
	static char out[1 << 16];
	while (fgets(line, sizeof line, stdin)) {
		struct trc_rec r;
		unsigned seq, clk, dir, len, fl;
		char hex[200];
		strbuf sb;
		memset(&r, 0, sizeof r);
		if (sscanf(line, "%u %u %u %u %u %199s", &seq, &clk, &dir, &len, &fl, hex) != 6 || strlen(hex) != 2u * OMIO_TRACE_MSG)
			return 1;
		for (u32 i = 0; i < OMIO_TRACE_MSG; i++) {
			int a = hexd(hex[2 * i]), b = hexd(hex[2 * i + 1]);
			if (a < 0 || b < 0) return 1;
			r.msg[i] = (u8)(a << 4 | b);
		}
		r.seq = seq; r.clock_s = clk; r.dir = (u8)dir; r.len = (u16)len; r.flags = (u8)fl;
		r.n = OMIO_TRACE_MSG;   /* a record built here holds the 48 bytes of its line; trc_prepare does not guess a length */
		trc_prepare(&r);
		if (mask) trc_mask(&r);
		sb_init(&sb, out, sizeof out);
		trc_text(&sb, &r);
		fwrite(out, 1, strlen(out), stdout);
		fputs("@@\n", stdout);
	}
	return 0;
}

int main(int argc, char **argv)
{
	if (argc == 3 && !strcmp(argv[1], "parse")) return do_parse(argv[2]);
	if (argc >= 2 && !strcmp(argv[1], "render")) return do_render(argc == 3 && !strcmp(argv[2], "--mask"));
	fprintf(stderr, "usage: trace_bytes parse <recording> | render [--mask] < records\n");
	return 2;
}
