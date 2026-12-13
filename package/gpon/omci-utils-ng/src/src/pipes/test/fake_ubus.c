/* SPDX-License-Identifier: GPL-2.0-only */
/*@ fake_ubus.c — TEST ONLY (src/pipes/test/omci_pipe_fe.py, W914): the /bin/ubus of omci_pipe's chroot. It records its argv
 * (NUL-separated, /tmp/ubus.argv), prints /tmp/ubus.reply (when it exists) on stdout and exits with the number in /tmp/ubus.rc
 * (default 0). A SEQUENCE of calls (omci_pipe's pages of `cli`, a busy answer asked again): call k (0, 1, …, counted in
 * /tmp/ubus.n) also records /tmp/ubus.argv.<k> and prefers /tmp/ubus.reply.<k> / /tmp/ubus.rc.<k> when they exist.
 * (Its home was src/rules/test/ until the rules engine left — W975 deleted it with that directory while test-pipes still built
 * it; W1334 part T18 put it back beside its one user.) */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void put_argv(const char *path, int argc, char **argv)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644), i;
	if (fd < 0)
		return;
	for (i = 0; i < argc; i++)
		if (write(fd, argv[i], strlen(argv[i]) + 1) < 0) break;
	close(fd);
}

static long get(const char *path, char *buf, size_t cap)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	long n;
	if (fd < 0)
		return -1;
	n = read(fd, buf, cap - 1);
	close(fd);
	if (n < 0)
		return -1;
	buf[n] = 0;
	return n;
}

int main(int argc, char **argv)
{
	static char buf[1 << 20];
	char path[64];
	long n;
	int fd, rc = 0, k = 0;
	if (get("/tmp/ubus.n", buf, sizeof buf) > 0)
		k = atoi(buf);
	fd = open("/tmp/ubus.n", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd >= 0) {
		n = snprintf(path, sizeof path, "%d", k + 1);
		if (write(fd, path, (size_t)n) < 0) n = 0;
		close(fd);
	}
	put_argv("/tmp/ubus.argv", argc, argv);
	snprintf(path, sizeof path, "/tmp/ubus.argv.%d", k);
	put_argv(path, argc, argv);
	snprintf(path, sizeof path, "/tmp/ubus.reply.%d", k);
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		fd = open("/tmp/ubus.reply", O_RDONLY | O_CLOEXEC);
	if (fd >= 0) {
		while ((n = read(fd, buf, sizeof buf)) > 0)
			if (write(1, buf, (size_t)n) != n) break;
		close(fd);
	}
	snprintf(path, sizeof path, "/tmp/ubus.rc.%d", k);
	if (get(path, buf, sizeof buf) > 0 || get("/tmp/ubus.rc", buf, sizeof buf) > 0)
		rc = atoi(buf);
	return rc;
}
