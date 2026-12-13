/* SPDX-License-Identifier: GPL-2.0-only */
/*@ uci_cache_co.c — D2 (r626, W715 P6): config_onu's per-process UCI package cache (co_sys.c uc_get), run under qemu on
 * files in a scratch directory (co_uci_dirs_set: the test build only). Every get must answer what an uncached `uci get`
 * (a fresh ucf_load, the pre-r626 path) answers at that moment, in every way another writer changes the files:
 *   libuci's `uci set` (appends to the delta), its commit (a new file renamed over the config; the delta truncated),
 *   a hand edit IN PLACE with the same size and the old mtime put back (ctime still moves), a delta removed, a package
 *   that appears later, more packages than the cache keeps, a package too large to keep beside the others;
 * and the cache must be dropped by this process's own commit and around every child (co_run).
 * It also counts loads: the second get of a kept, unchanged package parses nothing.
 * usage: uci_cache_co <scratch dir>     prints one line per check; rc 0 = all pass */
#include "co_sys.c"
#include <fcntl.h>
#include <sys/stat.h>
#include "str/str.h"
#include "arena/arena.h"
#include "io/io.h"
#include "ucf/ucf.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <time.h>

static char D[200], CONF[400], SAVE[400], LINK[64];
static int fails, passes;

#define CHECK(c, ...) do { if (c) passes++; else { fails++; dprintf(1, "FAIL %d: ", __LINE__); dprintf(1, __VA_ARGS__); dprintf(1, "\n"); } } while (0)

static void put(const char *dir, const char *name, const char *text)
{
	char p[300], t[310];
	snprintf(p, sizeof p, "%s/%s", dir, name);
	snprintf(t, sizeof t, "%s/.%s.new", dir, name);
	int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	io_write_all(fd, text, strlen(text));
	close(fd);
	rename(t, p);                                   /* libuci's commit: a new inode renamed over the old one */
}

static void append(const char *dir, const char *name, const char *text)
{
	char p[300];
	snprintf(p, sizeof p, "%s/%s", dir, name);
	int fd = open(p, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	io_write_all(fd, text, strlen(text));
	close(fd);
}

/* the pre-r626 answer: a fresh load of the package, nothing kept */
static int fresh(const char *key, char *out, u32 cap)
{
	static u8 mem[256 * 1024] __attribute__((aligned(8)));
	static char file[192 * 1024];
	char kb[160];
	char *pk, *se, *op, *va;
	struct arena a;
	ucf_pkg p;
	strbuf o;
	struct ucf_dirs d = { CONF, SAVE };
	strlcpy(kb, key, sizeof kb);
	if (ucf_split_ptr(kb, &pk, &se, &op, &va)) return -EINVAL;
	arena_init(&a, mem, sizeof mem);
	int r = ucf_load(&p, &a, pk, &d, file, sizeof file);
	if (r) { out[0] = 0; return r; }
	sb_init(&o, out, cap);
	r = ucf_get_joined(&p, se, op, &o);
	if (r) out[0] = 0;
	return r;
}

/* co_uci_get(key) must give the same return class and value as a fresh load; returns the value for the caller */
static const char *same(const char *key, const char *want)
{
	static char v[16384];
	char f[16384];
	int r = co_uci_get_raw(key, v, sizeof v);
	int fr = fresh(key, f, sizeof f);
	bool agree = (r == 0) == (fr == 0) && str_eq(v, f);
	CHECK(agree, "%s: cached %d '%.40s' vs a fresh load %d '%.40s'", key, r, v, fr, f);
	if (want) CHECK(str_eq(v, want), "%s = '%.40s', want '%s'", key, v, want);
	return v;
}

/* co_sys.c's own counters (this file includes it; they exist in the sandbox build only) */
static u32 loads(void) { return g_uc_loads; }
static u32 hits(void) { return g_uc_hits; }

int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	if (argc != 2) { dprintf(2, "usage: uci_cache_co <scratch dir>\n"); return 2; }
	/* the fixture is reached through a SHORT symlink, so the verdict does not depend on where the tree lives (the scratch dir
	 * of a git worktree is long enough that the cache's 160-byte path buffer did not fit: 18 checks failed there, none here); the
	 * long-path case is the last block below, run everywhere */ /*@ W912 */
	mkdir(argv[1], 0755);
	snprintf(LINK, sizeof LINK, "/tmp/uci_cache_co.%d", (int)getpid());
	unlink(LINK);
	if (symlink(argv[1], LINK) != 0) { dprintf(2, "uci_cache_co: cannot make %s\n", LINK); return 2; }
	strlcpy(D, LINK, sizeof D);
	snprintf(CONF, sizeof CONF, "%s/conf", D);
	snprintf(SAVE, sizeof SAVE, "%s/save", D);
	mkdir(D, 0755); mkdir(CONF, 0755); mkdir(SAVE, 0755);
	struct ucf_dirs d = { CONF, SAVE };
	co_uci_dirs_set(&d);
	co_log_init();
	put(CONF, "gpon", "config onu 'onu'\n\toption a '1'\n\toption b '2'\n\toption c 'xyz'\n");
	put(CONF, "network", "config interface 'lct'\n\toption ipaddr '192.168.1.10'\n");

	/* 1. one parse per package, then lookups */
	u32 l0 = loads();
	same("gpon.onu.a", "1");
	same("gpon.onu.b", "2");
	same("gpon.onu.missing", "");
	CHECK(loads() - l0 == 1 && hits() >= 2, "gpon parsed ONCE for three gets (loads %u, hits %u)", loads() - l0, hits());
	same("network.lct.ipaddr", "192.168.1.10");
	u32 l1 = loads();
	same("gpon.onu.c", "xyz");
	same("network.lct.ipaddr", "192.168.1.10");
	CHECK(loads() == l1, "two packages kept side by side (loads %u -> %u)", l1, loads());
	char o[64];
	CHECK(co_uci_get("gpon.onu.missing", o, sizeof o) == 1 && !o[0], "an absent option from a kept package: rc 1, empty");

	/* 2. another writer: `uci set` appends to the delta (created, then grown) */
	append(SAVE, "gpon", "gpon.onu.a='9'\n");
	same("gpon.onu.a", "9");
	append(SAVE, "gpon", "gpon.onu.b='8'\n");
	same("gpon.onu.b", "8");
	same("gpon.onu.a", "9");
	/* its commit: a new config file renamed over, the delta truncated */
	put(CONF, "gpon", "config onu 'onu'\n\toption a '9'\n\toption b '8'\n\toption c 'new'\n");
	{
		char p[300];
		snprintf(p, sizeof p, "%s/gpon", SAVE);
		int t = open(p, O_WRONLY | O_TRUNC | O_CLOEXEC, 0);
		if (t >= 0) close(t);
	}
	same("gpon.onu.c", "new");
	/* the delta removed */
	{
		char p[300];
		snprintf(p, sizeof p, "%s/gpon", SAVE);
		append(SAVE, "gpon", "gpon.onu.c='delta'\n");
		same("gpon.onu.c", "delta");
		unlink(p);
		same("gpon.onu.c", "new");
	}

	/* 3. a hand edit IN PLACE, same size, the old mtime put back: ctime still moves, so it is seen */
	{
		char p[300];
		struct stat st0;
		snprintf(p, sizeof p, "%s/gpon", CONF);
		same("gpon.onu.a", "9");
		stat(p, &st0);
		int t = open(p, O_WRONLY | O_CLOEXEC, 0);
		if (t < 0) t = -errno;
		const char *txt = "config onu 'onu'\n\toption a '7'\n\toption b '8'\n\toption c 'new'\n";
		io_write_all(t, txt, strlen(txt));
		close(t);
		struct timespec ts[2] = { st0.st_atim, st0.st_mtim };
		utimensat(AT_FDCWD, p, ts, 0);
		struct stat st1;
		stat(p, &st1);
		CHECK(st1.st_size == st0.st_size && st1.st_mtim.tv_sec == st0.st_mtim.tv_sec && st1.st_mtim.tv_nsec == st0.st_mtim.tv_nsec &&
		      st1.st_ino == st0.st_ino, "the in-place edit kept size, inode and mtime (the probe is the case it claims)");
		same("gpon.onu.a", "7");
	}

	/* 4. this process's own commit drops the cache */
	same("gpon.onu.b", "8");
	u32 l2 = loads();
	co_uci_set("gpon.onu.b", "own");
	co_uci_commit("gpon");
	same("gpon.onu.b", "own");
	same("network.lct.ipaddr", "192.168.1.10");       /* the commit re-used the arena: nothing kept may survive it */
	CHECK(loads() == l2 + 2, "both re-parsed after our own commit (loads %u -> %u)", l2, loads());

	/* 5. a child (co_run) drops it: the child may commit */
	same("gpon.onu.b", "own");
	u32 l3 = loads();
	const char *tru[] = { "/bin/true", NULL };
	co_run(tru, 5000);
	same("gpon.onu.b", "own");
	same("network.lct.ipaddr", "192.168.1.10");
	CHECK(loads() == l3 + 2, "both packages re-parsed after a child ran (loads %u -> %u)", l3, loads());

	/* 6. a package that does not exist yet is never kept as missing */
	char v[64];
	CHECK(co_uci_get("sfp_pins.@pin[2].pin", v, sizeof v) == 1, "absent package: rc 1");
	put(CONF, "sfp_pins", "config pin\n\toption pin '0'\nconfig pin\n\toption pin '1'\nconfig pin\n\toption pin '5'\n");
	same("sfp_pins.@pin[2].pin", "5");

	/* 7. more packages than the cache keeps, read round robin: every answer right */
	for (int i = 0; i < 7; i++) {
		char n[16], t[96];
		snprintf(n, sizeof n, "p%d", i);
		snprintf(t, sizeof t, "config s 's'\n\toption v 'val%d'\n", i);
		put(CONF, n, t);
	}
	for (int round = 0; round < 3; round++)
		for (int i = 0; i < 7; i++) {
			char k[32], w[16];
			snprintf(k, sizeof k, "p%d.s.v", i);
			snprintf(w, sizeof w, "val%d", i);
			same(k, w);
		}
	same("gpon.onu.b", "own");

	/* 8. a package that fills most of the arena, between small ones (the 70-KB goivalue of the sandbox's init_biggpon) */
	{
		static char big[120 * 1024];
		strbuf sb;
		sb_init(&sb, big, sizeof big);
		sb_puts(&sb, "config goi 'goi'\n\toption goivalue '");
		for (int i = 0; i < 100000; i++) sb_putc(&sb, (char)('a' + i % 26));
		sb_puts(&sb, "'\n\toption overwrite '1'\n");
		CHECK(sb_ok(&sb), "big package built");
		put(CONF, "goi", big);
		for (int round = 0; round < 3; round++) {
			same("goi.goi.overwrite", "1");
			same("gpon.onu.b", "own");
			same("network.lct.ipaddr", "192.168.1.10");
			same("p3.s.v", "val3");
		}
	}
	/*@ 9. TASKS #493 (W722): a package past BOTH first buffers — the 192 KiB file buffer and the 256 KiB arena (ucf
	 *    needs ~4x the largest value). Before #493 every get of it failed (-EFBIG: read as absent) and a commit of a
	 *    ~64 KB+ value failed (-ENOBUFS) without a word; now both buffers grow, the get answers, the commit saves, and
	 *    the small packages are still served afterwards. */
	{
		static char big[320 * 1024];
		char hv[64];
		strbuf sb;
		sb_init(&sb, big, sizeof big);
		sb_puts(&sb, "config goi 'goi'\n\toption goivalue '");
		for (int i = 0; i < 300000; i++) sb_putc(&sb, (char)('a' + i % 26));
		sb_puts(&sb, "'\n\toption overwrite '1'\n");
		CHECK(sb_ok(&sb), "huge package built");
		put(CONF, "huge", big);
		CHECK(co_uci_get("huge.goi.overwrite", hv, sizeof hv) == 0 && str_eq(hv, "1"), "huge get: %s", hv);
		co_uci_set("huge.goi.overwrite", "2");
		CHECK(co_uci_commit("huge") == 0, "huge commit saved");
		CHECK(co_uci_get("huge.goi.overwrite", hv, sizeof hv) == 0 && str_eq(hv, "2"), "huge after commit: %s", hv);
		CHECK(co_uci_get("huge.goi.goivalue", hv, sizeof hv) == 2, "huge goivalue present (rc 2: longer than any value this tool takes)");
		same("gpon.onu.b", "own");
		same("p3.s.v", "val3");
		CHECK(co_uci_pkg_err("huge") == 0 && co_uci_pkg_err("no_such_pkg") != 0, "co_uci_pkg_err");
	}
	/*@ N3 (D1, the r682 tester note's second reader): THE OP QUEUE never writes a part of a change. Until N3 it held 16 ops and
	 * dropped the 17th and every later one SILENTLY, and the commit wrote the rest. Now: QMAX (64) ops commit whole; one op past
	 * it, a key or value that does not fit, or a key that names no package / section -> that package's commit writes NOTHING
	 * (the file byte-identical), returns -ENOSPC and logs one line; another package's queued ops are unaffected, and the next
	 * change of the refused package commits normally. */
	{
		char k[64], qv[64], b0[4096], b1[4096];
		put(CONF, "q", "config s 's'\n\toption keep 'x'\n");
		put(CONF, "q2", "config s 's'\n\toption a 'old'\n");
		for (int i = 0; i < QMAX; i++) {
			snprintf(k, sizeof k, "q.s.o%d", i);
			snprintf(qv, sizeof qv, "v%d", i);
			co_uci_set(k, qv);
		}
		CHECK(co_uci_commit("q") == 0, "queue: %d ops (QMAX) committed", QMAX);
		CHECK(co_uci_get("q.s.o0", qv, sizeof qv) == 0 && str_eq(qv, "v0") && co_uci_get("q.s.o63", qv, sizeof qv) == 0 &&
		      str_eq(qv, "v63"), "queue: the first and the last of %d ops saved", QMAX);
		snprintf(k, sizeof k, "%s/q", CONF);
		long n0 = io_read_file(k, b0, sizeof b0 - 1);
		co_uci_set("q2.s.a", "new");                 /* another package's op, queued first: it must survive q's refusal */
		for (int i = 0; i < QMAX; i++) {             /* QMAX - 1 more fit beside it; the next one does not */
			snprintf(k, sizeof k, "q.s.p%d", i);
			co_uci_set(k, "y");
		}
		int r = co_uci_commit("q");
		snprintf(k, sizeof k, "%s/q", CONF);
		long n1 = io_read_file(k, b1, sizeof b1 - 1);
		CHECK(r == -ENOSPC && n0 > 0 && n0 == n1 && !memcmp(b0, b1, (size_t)n0),
		      "queue: an op past QMAX -> the package's commit writes nothing (rc %d, file %s)", r, n0 == n1 ? "same size" : "changed");
		CHECK(co_uci_get("q.s.p0", qv, sizeof qv) == 1, "queue: no op of the refused change saved");
		CHECK(co_uci_commit("q2") == 0 && co_uci_get("q2.s.a", qv, sizeof qv) == 0 && str_eq(qv, "new"),
		      "queue: another package's queued op kept and committed by its own commit");
		co_uci_set("q.s.after", "1");
		CHECK(co_uci_commit("q") == 0 && co_uci_get("q.s.after", qv, sizeof qv) == 0 && str_eq(qv, "1"),
		      "queue: after a refusal the next change commits");
		static char longv[CO_V + 8];
		memset(longv, 'z', sizeof longv - 1);
		co_uci_set("q.s.ok", "1");
		co_uci_set("q.s.toolong", longv);
		CHECK(co_uci_commit("q") == -ENOSPC && co_uci_get("q.s.ok", qv, sizeof qv) == 1,
		      "queue: a value that does not fit -> nothing of the change saved");
		co_uci_set("q.s.ok", "1");
		co_uci_set("q", "x");                        /* no section: not an op */
		CHECK(co_uci_commit("q") == -ENOSPC && co_uci_get("q.s.ok", qv, sizeof qv) == 1,
		      "queue: a key that names no section -> nothing of the change saved");
		co_uci_set("q.s.ok", "1");
		CHECK(co_uci_commit("q") == 0 && co_uci_get("q.s.ok", qv, sizeof qv) == 0, "queue: the latch is cleared by its refusal");
	}
	/*@ W912: a directory too long for the cache's path buffer — every get must still answer what a fresh load answers (its
	 * identity is unknown, so it is reloaded each time: no hit); until W912 it read as "absent" and kept a changed package */
	{
		static struct ucf_dirs dl;
		char L[300];
		snprintf(L, sizeof L, "%s/%0150d", LINK, 0);    /* the same length wherever the tree lives */
		mkdir(L, 0755);
		snprintf(CONF, sizeof CONF, "%s/conf", L);
		snprintf(SAVE, sizeof SAVE, "%s/save", L);
		mkdir(CONF, 0755); mkdir(SAVE, 0755);
		dl.confdir = CONF; dl.savedir = SAVE;
		co_uci_dirs_set(&dl);
		put(CONF, "gpon", "config onu 'onu'\n\toption a 'long1'\n");
		same("gpon.onu.a", "long1");
		u32 h0 = hits();
		put(CONF, "gpon", "config onu 'onu'\n\toption a 'long2'\n");
		same("gpon.onu.a", "long2");
		append(SAVE, "gpon", "gpon.onu.a='long3'\n");
		same("gpon.onu.a", "long3");
		CHECK(hits() == h0, "a path too long for the cache is never served from it (hits %u -> %u)", h0, hits());
	}
	unlink(LINK);
	dprintf(1, "uci_cache_co: %d checks, %d FAIL (loads %u, hits %u)\n", passes + fails, fails, loads(), hits());
	return fails ? 1 : 0;
}
