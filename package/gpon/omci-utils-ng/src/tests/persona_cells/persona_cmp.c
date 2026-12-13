/* SPDX-License-Identifier: GPL-2.0-only */
/*@ persona_cmp.c — THE COMPARISON behind persona.cells[].same (gpon_keys.h gk_compare: W1334 §5.6 C3), run on the rows of the
 * fixture documents beside it (tests/persona_cells/, persona_fixtures.py): a fixture's `same` is what the one pure function
 * answers for the fixture's own values, never typed. A TEST program: built for the host only, installed
 * nowhere.
 *   stdin, one row a line: FORM OWNER_VALUE OWNER_HEX MODEL_VALUE MODEL_HEX — tab-separated, each field the hex digits of its
 *   bytes, "-" for a field the row does not carry (null); the form is the row's (config_onu keys: `cell` rows' form column)
 *   stdout, one word a row: none · same · differs (GK_CMP_NONE / SAME / DIFFERS)
 * rc 0 every row read · 2 a line it cannot read (nothing more is printed). */
#include "gpon_keys.h"
#include <stdio.h>
#include <string.h>

/* one field: "-" -> NULL; else its hex digits decoded into buf (cap bytes, NUL-terminated); false = not a field */
static bool field(const char *t, char *buf, size_t cap, const char **out)
{
	size_t n = strlen(t), i;
	if (!strcmp(t, "-")) {
		*out = NULL;
		return true;
	}
	if (n % 2 || n / 2 >= cap)
		return false;
	for (i = 0; i < n / 2; i++) {
		unsigned v;
		if (sscanf(t + 2 * i, "%2x", &v) != 1)
			return false;
		buf[i] = (char)v;
	}
	buf[i] = 0;
	*out = buf;
	return strlen(buf) == i;   /* a NUL inside a field is no text */
}

int main(void)
{
	static char line[8192];
	static const char *const W[] = { "none", "same", "differs" };
	while (fgets(line, sizeof line, stdin)) {
		static char b[5][2048];
		const char *f[5];
		char *save = NULL, *tok = strtok_r(line, "\t\n", &save);
		int k = 0;
		for (; tok && k < 5; k++, tok = strtok_r(NULL, "\t\n", &save))
			if (!field(tok, b[k], sizeof b[k], &f[k]))
				break;
		if (k != 5 || tok || !f[0]) {
			fprintf(stderr, "persona_cmp: a line it cannot read (5 fields: FORM OV OH MV MH, hex or -)\n");
			return 2;
		}
		struct gk_cmp_side o = { f[1], f[2] }, m = { f[3], f[4] };
		int r = gk_compare(f[0], &o, &m);
		if (r < 0 || r > 2)
			return 2;
		puts(W[r]);
	}
	return 0;
}
