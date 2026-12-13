/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcidstub.c — test stand-in for /etc/init.d/omcid.sh in ident_test.py (TASKS #465, W518). Appends
 * "<basename> [arg]... {OMNG_OMCID_RESTART=<v>}" to /cfg/stub.log (the env part only when the variable is set: it is
 * how config_onu tells omcid.sh to skip its failsafe sleep), then acts out procd on the chroot's plain-directory /proc,
 * as /cfg/omcid_stub.mode says. `restart` does it in one call; `stop` and `start` (config_onu's re-registering restart,
 * TASKS #494) in two, the stopped process parked at /cfg/omcid_parked (its exe link kept) in between:
 *   absent / "newpid"  the fake omcid /proc/7777 becomes /proc/7778 (a new process of the same program)
 *   "none"             /proc/7777 disappears and nothing replaces it (omcid did not come back)
 *   "same"             nothing changes (the old process is still there, no new one)
 *   "lag"              procd's real stop: `stop` returns AT ONCE and a child parks /proc/7777 800 ms later and appends
 *                      "EXITED" to /cfg/stub.log (SIGTERM, then the process exits); `start` as "newpid". A `start` that
 *                      finds /proc/7777 still there appends "OVERLAP" — a second omcid started while the first was alive.
 * Static MIPS, so it runs in a chroot that has no shell. Exit 0 (or the number in /cfg/omcid_stub.rc). */
#include "base/base.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>

int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	char line[1024], mode[16] = "newpid", rcb[8];
	strbuf sb;
	sb_init(&sb, line, sizeof line);
	const char *b = argc > 0 && argv[0] ? strrchr(argv[0], '/') : NULL;
	sb_puts(&sb, b ? b + 1 : "?");
	for (int i = 1; i < argc; i++) {
		sb_puts(&sb, " [");
		sb_puts(&sb, argv[i]);
		sb_putc(&sb, ']');
	}
	const char *e = getenv("OMNG_OMCID_RESTART");
	if (e) {
		sb_puts(&sb, " {OMNG_OMCID_RESTART=");
		sb_puts(&sb, e);
		sb_putc(&sb, '}');
	}
	sb_putc(&sb, '\n');
	int fd = open("/cfg/stub.log", O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
	if (fd < 0) return 1;
	io_write_all(fd, line, sb.len);
	close(fd);
	long n = io_read_file("/cfg/omcid_stub.mode", mode, sizeof mode - 1);
	if (n > 0) {
		mode[n] = 0;
		if (mode[n - 1] == '\n') mode[n - 1] = 0;
	}
	const char *verb = argc > 1 ? argv[1] : "";
	if (str_eq(mode, "lag")) {
		if (str_eq(verb, "stop")) {
			if (fork() == 0) {
				mono_sleep_ms(800);
				rename("/proc/7777", "/cfg/omcid_parked");
				fd = open("/cfg/stub.log", O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
				if (fd >= 0) {
					io_write_all(fd, "EXITED\n", 7);
					close(fd);
				}
				_exit(0);
			}
		} else if (str_eq(verb, "start")) {
			if (access("/proc/7777/exe", 0) == 0 || access("/proc/7777", 0) == 0) {
				fd = open("/cfg/stub.log", O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
				if (fd >= 0) {
					io_write_all(fd, "OVERLAP\n", 8);
					close(fd);
				}
			}
			rename("/cfg/omcid_parked", "/proc/7778");
		}
	} else if (str_eq(mode, "newpid")) {
		if (str_eq(verb, "stop")) rename("/proc/7777", "/cfg/omcid_parked");
		else if (str_eq(verb, "start")) rename("/cfg/omcid_parked", "/proc/7778");
		else rename("/proc/7777", "/proc/7778");
	} else if (str_eq(mode, "none") && !str_eq(verb, "start")) {
		unlink("/proc/7777/exe");
		rmdir("/proc/7777");
	}
	n = io_read_file("/cfg/omcid_stub.rc", rcb, sizeof rcb - 1);
	if (n > 0) {
		rcb[n] = 0;
		return (int)(rcb[0] - '0');
	}
	return 0;
}
