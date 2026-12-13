/* SPDX-License-Identifier: GPL-2.0-only */
/*@ strip_lib_test.c — libomng_strip (omng_strip.h, W891) driven like the program, for strip_uc_test.py --c-lib.
 *
 *   strip_lib_test [--keep-personal] <schema> <tool> <doc>      the program's command line, through the library: the schema
 *                                                               loaded and compiled, the document stripped (omng_strip_path);
 *                                                               stdout / exit 2 exactly as the program
 *   strip_lib_test --batch <schema> <list> <outdir>             ONE process, the schema compiled once per mode, then every
 *                                                               line `<0|1> <tool> <doc>` of <list> stripped in order:
 *                                                               <outdir>/<n>.out (the output) or <n>.err (refused)
 * The batch mode is the logger's use (compile once, strip many): strip_uc_test.py compares each <n>.out byte for byte with the
 * program's stdout for the same case, in a shuffled order, so state carried from one document to the next would show.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "omng_strip.h"

static int one(int argc, char **argv)
{
	int keep = argc == 5 && !strcmp(argv[1], "--keep-personal");
	if (keep) { argv++; argc--; }
	if (argc != 4 || argv[1][0] == '-') { fprintf(stderr, "strip_lib_test: usage\n"); return 2; }
	const char *err = NULL;
	struct omng_strip_schema *s = omng_strip_schema_load(argv[1], keep, NULL, &err);
	if (!s) { fprintf(stderr, "strip_lib_test: %s\n", err); return 2; }
	char *out = NULL;
	size_t n = 0;
	int rc = omng_strip_path(s, argv[2], argv[3], &out, &n, &err);
	if (!rc && fwrite(out, 1, n, stdout) != n) rc = -1;
	if (rc) fprintf(stderr, "strip_lib_test: %s\n", err);
	free(out);
	omng_strip_schema_free(s);
	return rc ? 2 : 0;
}

static int batch(const char *schema, const char *list, const char *outdir)
{
	struct omng_strip_schema *s[2] = { NULL, NULL };
	const char *serr[2] = { NULL, NULL };
	int loads = 0;
	FILE *f = fopen(list, "r");
	if (!f) return 3;
	char line[4096];
	long i = 0;
	while (fgets(line, sizeof line, f)) {
		char tool[256], doc[3800];
		int k;
		if (sscanf(line, "%d %255s %3799[^\n]", &k, tool, doc) != 3 || (k != 0 && k != 1)) { fclose(f); return 3; }
		if (!s[k] && !serr[k]) { s[k] = omng_strip_schema_load(schema, k, NULL, &serr[k]); loads++; }
		char path[4200];
		char *out = NULL;
		size_t n = 0;
		const char *err = serr[k];
		int rc = s[k] ? omng_strip_path(s[k], tool, doc, &out, &n, &err) : -1;
		snprintf(path, sizeof path, "%s/%ld.%s", outdir, i, rc ? "err" : "out");
		FILE *o = fopen(path, "wb");
		if (!o) { fclose(f); return 3; }
		if (rc) fprintf(o, "%s\n", err);
		else fwrite(out, 1, n, o);
		fclose(o);
		free(out);
		i++;
	}
	fclose(f);
	printf("strip_lib_test: %ld document(s), %d schema compile(s), %zu + %zu bytes mapped\n", i, loads,
	       omng_strip_schema_bytes(s[0]), omng_strip_schema_bytes(s[1]));
	omng_strip_schema_free(s[0]);
	omng_strip_schema_free(s[1]);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc == 5 && !strcmp(argv[1], "--batch")) return batch(argv[2], argv[3], argv[4]);
	return one(argc, argv);
}
