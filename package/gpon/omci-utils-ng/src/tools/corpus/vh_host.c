/* SPDX-License-Identifier: GPL-2.0-only */
/* vh_host.c — TEST ONLY (TASKS #672 step 0, W961: the corpus runner). omng vlan_hw's PURE walk (src/vlan_hw/vh.c: vh_collect, the
 * rule decoder and the JSON — the unit's own reader, not a second decoder) run on the HOST over a CLI that answers from a REPLY
 * MAP: the driver's reply text for every command the walk can send, made by corpus_run.py from the fake driver's end state.
 *
 *   vh_host MAP.tsv            the vlan_hw SECTION ({"gem_ports":[…],…,"calls":N,"errors":[…],"cost_ms":0}) on stdout
 *
 * MAP.tsv: one line per command, `<command>\t<reply>` (the reply without its line terminator; a command the map lacks is
 * answered as the driver answers a refused CLI call: -EIO, no text — vh_collect then skips it, never invents a row). Built with
 * the tree's own vh.c / qh.c / ngd_live.c / omng_status.c and lib/ (corpus_run.py compiles it per image tree: the vlan_hw of the
 * image that made a report reads that report's state). Exit 0 printed · 2 usage / unreadable map / the document did not fit.
 */
#include "vh.h"
#include <errno.h>
#ifdef RT_API                               /* a tree from before TASKS #608 (2) W833 (r653 / r657): rt/'s string builder */
#define strbuf rt_sb
#define sb_init rt_sb_init
#define sb_ok rt_sb_ok
#endif
#ifdef VH_MAX_ERRORS                        /* a tree from before W1355 (TASKS #792 X4): vlan_hw's own copy of qos_hw's io types */
#define qh_io vh_io
#define qh_opts vh_opts
#define QH_REPLY_CAP VH_REPLY_CAP
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct ent { char *cmd; char *rep; };
static struct ent *E;
static size_t NE;

static int cmp_ent(const void *a, const void *b)
{
	return strcmp(((const struct ent *)a)->cmd, ((const struct ent *)b)->cmd);
}

static long call(void *ctx, const char *cmd, char *reply, u32 cap)
{
	struct ent key = { (char *)cmd, NULL }, *hit;
	size_t n;
	(void)ctx;
	hit = bsearch(&key, E, NE, sizeof *E, cmp_ent);
	if (!hit) return -EIO;
	n = strlen(hit->rep);
	if (n + 1 > cap) n = cap - 1;
	memcpy(reply, hit->rep, n);
	reply[n] = 0;
	return (long)n;
}

int main(int argc, char **argv)
{
	static char reply[QH_REPLY_CAP];
	static char out[1024 * 1024];
	struct qh_opts o = { VH_GEM_IDS, NULL, 0 };
	struct qh_io io;
	strbuf sb;
	FILE *f;
	char *line = NULL;
	size_t cap = 0, ecap = 0;
	ssize_t len;
	if (argc != 2) {
		fprintf(stderr, "usage: vh_host MAP.tsv\n");
		return 2;
	}
	f = fopen(argv[1], "r");
	if (!f) {
		fprintf(stderr, "vh_host: cannot read %s\n", argv[1]);
		return 2;
	}
	while ((len = getline(&line, &cap, f)) >= 0) {
		char *tab;
		while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
		tab = strchr(line, '\t');
		if (!tab) continue;
		*tab = 0;
		if (NE == ecap) {
			ecap = ecap ? 2 * ecap : 8192;
			E = realloc(E, ecap * sizeof *E);
			if (!E) return 2;
		}
		E[NE].cmd = strdup(line);
		E[NE].rep = strdup(tab + 1);
		NE++;
	}
	fclose(f);
	free(line);
	qsort(E, NE, sizeof *E, cmp_ent);
	memset(&io, 0, sizeof io);
	io.call = call;
	io.reply = reply;
	io.cap = sizeof reply;
	io.now_ms = NULL;
	sb_init(&sb, out, sizeof out);
	vh_collect(&io, &sb, &o);
	if (!sb_ok(&sb)) {
		fprintf(stderr, "vh_host: the section does not fit\n");
		return 2;
	}
	fwrite(sb.buf, 1, sb.len, stdout);
	fputc('\n', stdout);
	return 0;
}
