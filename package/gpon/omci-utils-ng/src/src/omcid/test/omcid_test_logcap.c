/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_logcap.c — the -l log file's size bound (TASKS #636, W824; omcid_logcap.h). An in-memory file system: up to four
 * named files, fds point at files (a rename keeps the fd on its file, as POSIX does), O_APPEND writes. Asserts the BOUND (never
 * more than cap + one line per generation, never more than two generations) and the CONTENT (no line lost between the two
 * generations at a rotation, the newest line always in <path>), and both fallbacks (rename fails; reopen fails). */
#include "omcid_test.h"
#include "omcid_logcap.h"
#include "str/str.h"
#include <string.h>
#include <stdio.h>

#define FS_FILES 4
#define FS_CAP   8192
static struct fs_file { char name[300]; char data[FS_CAP]; u32 len; bool used; } g_fs[FS_FILES];
static int g_fd_file[16];           /* fd -> file index, -1 closed */
static bool g_fail_rename, g_fail_open_after_first;
static int g_opens;

static int fs_find(const char *name)
{
	for (int i = 0; i < FS_FILES; i++)
		if (g_fs[i].used && str_eq(g_fs[i].name, name))
			return i;
	return -1;
}
static int fs_open_trunc(void *u, const char *path)
{
	(void)u;
	if (g_fail_open_after_first && g_opens++ > 0)
		return -13;
	int f = fs_find(path);
	if (f < 0) {
		for (f = 0; f < FS_FILES && g_fs[f].used; f++)
			;
		if (f == FS_FILES)
			return -28;
		g_fs[f].used = true;
		strlcpy(g_fs[f].name, path, sizeof g_fs[f].name);
	}
	g_fs[f].len = 0;
	for (int fd = 3; fd < 16; fd++)
		if (g_fd_file[fd] < 0) {
			g_fd_file[fd] = f;
			return fd;
		}
	return -24;
}
static long fs_write(void *u, int fd, const void *p, u32 n)
{
	(void)u;
	struct fs_file *f = &g_fs[g_fd_file[fd]];
	if (f->len + n > FS_CAP)
		return -27;
	memcpy(f->data + f->len, p, n);
	f->len += n;
	return (long)n;
}
static int fs_rename(void *u, const char *from, const char *to)
{
	(void)u;
	if (g_fail_rename)
		return -1;
	int a = fs_find(from), b = fs_find(to);
	if (a < 0)
		return -2;
	if (b >= 0) {
		for (int fd = 0; fd < 16; fd++)   /* the model keeps no inode for an open, replaced file: refuse that case */
			if (g_fd_file[fd] == b)
				return -16;
		g_fs[b].used = false;   /* the old .1 replaced */
	}
	strlcpy(g_fs[a].name, to, sizeof g_fs[a].name);
	return 0;
}
static int fs_truncate(void *u, int fd) { (void)u; g_fs[g_fd_file[fd]].len = 0; return 0; }
static void fs_close(void *u, int fd) { (void)u; g_fd_file[fd] = -1; }
static const struct omcid_logcap_ops g_ops = { fs_open_trunc, fs_write, fs_rename, fs_truncate, fs_close, NULL };

static void fs_reset(void)
{
	memset(g_fs, 0, sizeof g_fs);
	for (int i = 0; i < 16; i++)
		g_fd_file[i] = -1;
	g_fail_rename = g_fail_open_after_first = false;
	g_opens = 0;
}
static u32 fs_len(const char *name) { int f = fs_find(name); return f < 0 ? 0 : g_fs[f].len; }
static bool fs_has(const char *name, const char *needle)
{
	int f = fs_find(name);
	char tmp[FS_CAP + 1];
	if (f < 0)
		return false;
	memcpy(tmp, g_fs[f].data, g_fs[f].len);
	tmp[g_fs[f].len] = 0;
	return strstr(tmp, needle) != NULL;
}
static int fs_count(void)
{
	int n = 0;
	for (int i = 0; i < FS_FILES; i++)
		n += g_fs[i].used;
	return n;
}

static void t_logcap_rotates(void)
{
	struct omcid_logcap l = { .fd = -1 };
	char line[64];
	u32 maxlen = 0;
	bool lost = false;
	fs_reset();
	expect(omcid_logcap_open(&l, &g_ops, "/tmp/log/omcid_debug", 2048) == 0 && fs_count() == 1, "logcap: opened");
	for (int i = 0; i < 400; i++) {
		snprintf(line, sizeof line, "[omcid] line %04d of a long session", i);
		omcid_logcap_line(&l, line);
		maxlen = fs_len("/tmp/log/omcid_debug") > maxlen ? fs_len("/tmp/log/omcid_debug") : maxlen;
		if (!fs_has("/tmp/log/omcid_debug", line))
			lost = true;   /* the newest line is always in <path> */
		if (i > 0) {        /* and the one before it in <path> or <path>.1: nothing lost at a rotation */
			char prev[64];
			snprintf(prev, sizeof prev, "[omcid] line %04d of a long session", i - 1);
			if (!fs_has("/tmp/log/omcid_debug", prev) && !fs_has("/tmp/log/omcid_debug.1", prev))
				lost = true;
		}
	}
	expect(maxlen <= 2048 + 64, "logcap: <path> never grows past the cap + one line");
	expect(fs_len("/tmp/log/omcid_debug.1") <= 2048 + 64, "logcap: <path>.1 holds at most one generation");
	expect(fs_count() == 2, "logcap: two generations at most (<path>, <path>.1)");
	expect(!lost, "logcap: the newest line in <path>, the previous one in <path> or <path>.1 (none lost at a rotation)");
	expect(l.rotations >= 5, "logcap: 400 lines of ~40 B at a 2 KiB cap rotated");
	expect(fs_has("/tmp/log/omcid_debug", "the earlier log lines are in /tmp/log/omcid_debug.1"),
	       "logcap: a new generation names where the earlier lines went");
	omcid_logcap_close(&l);
	expect(l.fd == -1, "logcap: closed");
	omcid_logcap_line(&l, "after close");   /* nothing, no crash */
}

static void t_logcap_fallbacks(void)
{
	struct omcid_logcap l = { .fd = -1 };
	fs_reset();
	g_fail_rename = true;
	expect(omcid_logcap_open(&l, &g_ops, "/tmp/log/omcid_debug", 1024) == 0, "logcap: opened (rename refused)");
	for (int i = 0; i < 200; i++)
		omcid_logcap_line(&l, "[omcid] a line of thirty-odd bytes");
	expect(fs_len("/tmp/log/omcid_debug") <= 1024 + 64 && fs_count() == 1,
	       "logcap: rename refused -> the file emptied in place, still bounded, still one file");
	expect(fs_has("/tmp/log/omcid_debug", "the log was emptied: it reached its size limit"), "logcap: the in-place restart says so");
	omcid_logcap_close(&l);

	fs_reset();
	g_fail_open_after_first = true;
	l = (struct omcid_logcap){ .fd = -1 };
	expect(omcid_logcap_open(&l, &g_ops, "/tmp/log/omcid_debug", 1024) == 0, "logcap: opened (later opens refused)");
	for (int i = 0; i < 200; i++)
		omcid_logcap_line(&l, "[omcid] a line of thirty-odd bytes");
	expect(fs_len("/tmp/log/omcid_debug") <= 1024 + 64 && fs_find("/tmp/log/omcid_debug.1") < 0 && fs_count() == 1,
	       "logcap: the new open refused -> renamed back and emptied in place: one file, bounded");
	omcid_logcap_close(&l);

	/* a reload to a path that cannot be opened keeps the old file */
	fs_reset();
	l = (struct omcid_logcap){ .fd = -1 };
	expect(omcid_logcap_open(&l, &g_ops, "/tmp/log/omcid_debug", 1024) == 0, "logcap: opened");
	g_fail_open_after_first = true;
	g_opens = 1;
	expect(omcid_logcap_open(&l, &g_ops, "/tmp/elsewhere", 1024) < 0 && l.fd >= 0 && str_eq(l.path, "/tmp/log/omcid_debug"),
	       "logcap: a reopen that fails keeps the file it had");
	omcid_logcap_line(&l, "still here");
	expect(fs_has("/tmp/log/omcid_debug", "still here"), "logcap: ... and keeps writing it");
	omcid_logcap_close(&l);
}

OMCID_UTEST(t_logcap_rotates);
OMCID_UTEST(t_logcap_fallbacks);
