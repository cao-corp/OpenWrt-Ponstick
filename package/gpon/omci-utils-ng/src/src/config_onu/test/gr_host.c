/* SPDX-License-Identifier: GPL-2.0-only */
/*@ gr_host.c — co_goirec.c (the calibration record block, W1434 ZA) on the host with ASan/UBSan, for co_goirec_test.py.
 *   gr_host --extract REC SIZE STORE FILE DIR OUTDIR   co_goirec_extract on the file REC with that format; the result files
 *                                                      written under OUTDIR/<path> (nothing when it refuses); one JSON line:
 *                                                      {"rc":N,"why":"…","vapd_built":0|1,"files":[["path",size,mode],…]}
 *   gr_host --normal IN OUT                            co_goirec_normal on IN; OUT = the result; {"rc":N,"why":"…","len":N}
 * The why texts are the record's REASONS (no value of a record is ever in them); the test prints nothing of a private
 * record but its verdicts. rc 0 = the line was printed, 2 = usage / I/O. */
#include "co_goirec.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static u8 g_in[CO_GOIREC_REC_MAX + 1];
static struct co_goirec g_r;
static char g_out[CO_GOIREC_FILE_MAX + 1];

static long slurp(const char *p, u8 *b, u32 cap)
{
	FILE *f = fopen(p, "rb");
	if (!f) return -1;
	size_t n = fread(b, 1, cap, f);
	fclose(f);
	return (long)n;
}

static void jstr(const char *s)
{
	putchar('"');
	for (; *s; s++) {
		if (*s == '"' || *s == '\\') printf("\\%c", *s);
		else if ((unsigned char)*s < 0x20) printf("\\u%04x", (unsigned char)*s);
		else putchar(*s);
	}
	putchar('"');
}

static int put_file(const char *dir, const char *rel, const u8 *d, u32 n)
{
	char p[1024];
	snprintf(p, sizeof p, "%s/%s", dir, rel);
	mkdir(dir, 0755);
	for (char *s = p + strlen(dir) + 1; (s = strchr(s, '/')); s++) {
		*s = 0;
		mkdir(p, 0755);
		*s = '/';
	}
	FILE *f = fopen(p, "wb");
	if (!f) return -1;
	bool ok = fwrite(d, 1, n, f) == n;
	return fclose(f) || !ok ? -1 : 0;
}

int main(int argc, char **argv)
{
	char wb[512];
	strbuf why;
	sb_init(&why, wb, sizeof wb);
	if (argc == 8 && !strcmp(argv[1], "--extract")) {
		long n = slurp(argv[2], g_in, sizeof g_in);
		if (n < 0) return 2;
		struct co_goirec_fmt f = { (u32)strtoul(argv[3], 0, 0), (u32)strtoul(argv[4], 0, 0), (u32)strtoul(argv[5], 0, 0), argv[6] };
		int rc = co_goirec_extract(&g_r, g_in, (u32)n, &f, &why);
		printf("{\"rc\":%d,\"why\":", rc);
		jstr(sb_str(&why));
		printf(",\"vapd_built\":%d,\"files\":[", rc == 0 && g_r.vapd_built);
		for (u32 i = 0; rc == 0 && i < CO_GOIREC_NFILES; i++) {
			if (put_file(argv[7], g_r.f[i].path, g_r.f[i].data, g_r.f[i].size)) return 2;
			printf("%s[", i ? "," : "");
			jstr(g_r.f[i].path);
			printf(",%u,%u]", g_r.f[i].size, g_r.f[i].mode);
		}
		printf("]}\n");
		return 0;
	}
	if (argc == 4 && !strcmp(argv[1], "--normal")) {
		long n = slurp(argv[2], g_in, sizeof g_in - 1);
		if (n < 0) return 2;
		u32 ol = 0;
		int rc = co_goirec_normal((const char *)g_in, (u32)n, g_out, sizeof g_out, &ol, &why);
		if (rc == 0) {
			FILE *f = fopen(argv[3], "wb");
			if (!f || fwrite(g_out, 1, ol, f) != ol || fclose(f)) return 2;
		}
		printf("{\"rc\":%d,\"why\":", rc);
		jstr(sb_str(&why));
		printf(",\"len\":%u}\n", rc == 0 ? ol : 0);
		return 0;
	}
	fputs("usage: gr_host --extract REC SIZE STORE FILE DIR OUTDIR | --normal IN OUT\n", stderr);
	return 2;
}
