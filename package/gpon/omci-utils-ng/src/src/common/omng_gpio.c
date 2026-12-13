/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_gpio.c — a SoC pin number → this kernel's sysfs GPIO number, read from /sys/class/gpio (omng_gpio.h: the why and
 * the PURE half). */
#define _GNU_SOURCE
#include "omng_gpio.h"
#include "io/io.h"
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>

/*@ the sysfs number of SoC pin `pin` under <root>/sys/class/gpio ("" on the unit): >= 0, or -1 (a falcon bank is listed
 * but none holds the pin, the pin's bank chip cannot be read, or a path does not fit). No falcon bank listed: `pin` itself.
 * (A path that does not fit used to be cut short and read as "no directory" = the pin itself — found by gpio_test's long
 * fixture roots; on the unit the root is "" and every path is short.) */
long omng_gpio_num_at(const char *root, u32 pin)
{
	static u8 dbuf[2048] __attribute__((aligned(8)));
	char dir[240], p[320], lb[32], bs[16], ng[16];
	bool falcon = false;
	long found = -1;
	int dl = snprintf(dir, sizeof dir, "%s/sys/class/gpio", root);
	if (dl < 0 || (size_t)dl >= sizeof dir)
		return -1;
	int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
	if (fd < 0)
		return (long)pin;
	for (;;) {
		long got = posix_getdents(fd, dbuf, sizeof dbuf, 0);
		if (got < 0) got = -errno;
		if (got <= 0)
			break;
		for (long o = 0; o + 19 < got;) {
			u16 reclen;                          /* struct linux_dirent64: ino 8, off 8, reclen 2, type 1, name */
			memcpy(&reclen, dbuf + o + 16, sizeof reclen);
			const char *name = (const char *)dbuf + o + 19;
			if (!reclen)
				break;
			o += reclen;
			if (strncmp(name, "gpiochip", 8) != 0 || strlen(name) > 40)   /* + dir: always fits p */
				continue;
			snprintf(p, sizeof p, "%s/%s/label", dir, name);
			if (io_read_file(p, lb, sizeof lb) <= 0)
				continue;
			long bank = omng_gpio_bank(lb);
			if (bank < 0)
				continue;
			falcon = true;
			if ((u32)bank != pin / 32u)
				continue;
			snprintf(p, sizeof p, "%s/%s/base", dir, name);
			if (io_read_file(p, bs, sizeof bs) <= 0)
				continue;
			snprintf(p, sizeof p, "%s/%s/ngpio", dir, name);
			if (io_read_file(p, ng, sizeof ng) <= 0)
				continue;
			found = omng_gpio_line(bs, ng, pin % 32u);
		}
	}
	close(fd);
	return falcon ? found : (long)pin;
}

long omng_gpio_num(u32 pin)
{
	return omng_gpio_num_at("", pin);
}
