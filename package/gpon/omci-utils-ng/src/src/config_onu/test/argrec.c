/* SPDX-License-Identifier: GPL-2.0-only */
/*@ argrec.c — test stand-in for /usr/sbin/sfp_i2c in guard_test.sh (W495): appends "<basename> [arg]...\n" to
 * /cfg/stub.log (the W467 stub format) and exits 0. Static MIPS, so it runs in a chroot that has no shell.
 * TASKS #465 Phase 2 (W762): when /cfg/argrec<argv[1]>.out exists (e.g. /cfg/argrec-g.out), its bytes are written to stdout —
 * what `sfp_i2c -g` prints ("nSerial=<serial>"), which config_onu now captures. TASKS #620: it also stands in for /bin/ubus
 * (argv[1] "-t": /cfg/argrec-t.out = omcid's reply) and plays /cfg/argrec<argv[1]>.rc as its exit code. */
#include "base/base.h"
#include "str/str.h"
#include "io/io.h"
#include <string.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>

static int co_rc(const char *s)
{
	int v = 0;
	for (; *s >= '0' && *s <= '9'; s++) v = v * 10 + (*s - '0');
	return v;
}

int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	char line[1024];
	strbuf sb;
	sb_init(&sb, line, sizeof line);
	const char *b = argc > 0 && argv[0] ? strrchr(argv[0], '/') : NULL;
	sb_puts(&sb, b ? b + 1 : (argc > 0 && argv[0] ? argv[0] : "?"));
	for (int i = 1; i < argc; i++) {
		sb_puts(&sb, " [");
		sb_puts(&sb, argv[i]);
		sb_putc(&sb, ']');
	}
	sb_putc(&sb, '\n');
	int fd = open("/cfg/stub.log", O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
	if (fd < 0) return 1;
	io_write_all(fd, line, sb.len);
	close(fd);
	if (argc > 1 && strlen(argv[1]) < 64) {
		char path[96], out[512];
		snprintf(path, sizeof path, "/cfg/argrec%s.out", argv[1]);
		long n = io_read_file(path, out, sizeof out);
		if (n > 0) io_write_all(1, out, (size_t)n);
		/* /cfg/argrec<argv[1]>.rc holds the exit code to play (a failing `ubus call`, a failing `sfp_i2c -g`) */ /*@ TASKS #620 */
		snprintf(path, sizeof path, "/cfg/argrec%s.rc", argv[1]);
		n = io_read_file(path, out, sizeof out - 1);
		if (n > 0) {
			out[n] = 0;
			return co_rc(out);
		}
	}
	return 0;
}
