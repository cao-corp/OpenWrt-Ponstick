/* SPDX-License-Identifier: GPL-2.0-only */
/* gpio_test.c — omng_gpio.h (TASKS #550), driven by gpio_test.py (make test-common-gpio).
 *
 *   gpio_test <root> <pin>...                    (MIPS) one line per pin: "<pin> <sysfs number>" (-1: no falcon bank holds it)
 *   gpio_test --chip <label> <base> <ngpio> <pin> (host + MIPS) omng_gpio_chip's answer for one chip (the pure half)
 */
#include "omng_gpio.h"
#include "str/str.h"
#include "parse/parse.h"
#include <stdio.h>

#if defined(__mips__)
#define OUT(...) dprintf(1, __VA_ARGS__)
#else
#define OUT(...) printf(__VA_ARGS__)
#endif

int main(int argc, char **argv)
{
	u32 pin;
	if (argc == 6 && str_eq(argv[1], "--chip")) {
		if (parse_u32_full(argv[5], 10, &pin))
			return 3;
		OUT("%ld\n", omng_gpio_chip(argv[2], argv[3], argv[4], pin));
		return 0;
	}
#if defined(__mips__)
	if (argc >= 3) {
		for (int i = 2; i < argc; i++) {
			if (parse_u32_full(argv[i], 10, &pin)) {
				OUT("%s bad\n", argv[i]);
				continue;
			}
			OUT("%s %ld\n", argv[i], omng_gpio_num_at(argv[1], pin));
		}
		return 0;
	}
#endif
	OUT("usage: gpio_test <root> <pin>... (MIPS) | gpio_test --chip <label> <base> <ngpio> <pin>\n");
	return 3;
}
