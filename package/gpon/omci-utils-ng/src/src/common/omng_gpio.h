/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_gpio.h — a SoC pin number → this kernel's sysfs GPIO number (TASKS #550, 2026-10-09).
 *
 * Every pin our tools and the stored configs name (sfp_pins' los pin, the ToD pin 2, …) is the SoC's own number: bank * 32 +
 * offset — what the stock 3.10 kernel's fixed GPIO bases made it. This kernel registers the falcon banks at DYNAMIC bases
 * (kernel patch 916: gpiolib's "Static allocation of GPIO base is deprecated" is gone), so /sys/class/gpio (export, gpioN/,
 * unexport) speaks another number: the bank chip's base + the offset. (/sys/kernel/debug/gpio speaks a THIRD one on kernel
 * 6.18 — each line's offset within its chip, under a header naming the chip — and no tool of ours reads a line's state from
 * it: W812.) The bank chip is the
 * gpiochip whose `label` is "gpio<bank>" (gpio-falcon.c); its `base` and `ngpio` are read at the call.
 * On a kernel with the fixed bases (bank * 32) the answer is the pin itself; with no falcon chip listed at all (a sandbox
 * without gpiochip entries) the pin is taken as its own number. The PURE half below is static inline (the host tests and
 * gpio_test's C mutants build it); the reader of /sys/class/gpio is omng_gpio.c. */
#ifndef OMNG_GPIO_H
#define OMNG_GPIO_H

#include "base/base.h"
#include <string.h>

/* the decimal at s (up to the first non-digit); -1 when there is none */
static inline long omng_gpio_dec(const char *s)
{
	long v = 0;
	int d = 0;
	while (*s >= '0' && *s <= '9' && d < 10) {
		v = v * 10 + (*s++ - '0');
		d++;
	}
	return d ? v : -1;
}

/* PURE: the bank a gpiochip label names — "gpio" + one or two digits, nothing after but the newline (gpio-falcon.c's
 * labels; gpio_setup.sh's gpio_num reads the same ones) — or -1 when the chip is no falcon bank */
static inline long omng_gpio_bank(const char *label)
{
	if (strncmp(label, "gpio", 4) != 0)
		return -1;
	long bank = omng_gpio_dec(label + 4);
	const char *e = label + 4;
	while (*e >= '0' && *e <= '9') e++;
	if (bank < 0 || e - (label + 4) > 2 || (*e && *e != '\n'))
		return -1;
	return bank;
}

/* PURE: the number of the line at `off` of a bank whose base/ngpio texts are given; -1 past its last line or unparsable */
static inline long omng_gpio_line(const char *base, const char *ngpio, u32 off)
{
	long b = omng_gpio_dec(base), n = omng_gpio_dec(ngpio);
	if (b < 0 || n < 0 || (long)off >= n)
		return -1;
	return b + (long)off;
}

/* PURE: one chip's answer for SoC pin `pin`: its number when the chip is the pin's bank, -2 when the chip is a falcon bank
 * but not the pin's, -3 when it is no falcon bank, -1 when it is the pin's bank and the pin is past its last line */
static inline long omng_gpio_chip(const char *label, const char *base, const char *ngpio, u32 pin)
{
	long bank = omng_gpio_bank(label);
	if (bank < 0)
		return -3;
	if ((u32)bank != pin / 32u)
		return -2;
	return omng_gpio_line(base, ngpio, pin % 32u);
}

/*@ the sysfs number of SoC pin `pin` under <root>/sys/class/gpio ("" on the unit): >= 0, or -1 (a falcon bank is listed
 * but none holds the pin, the pin's bank chip cannot be read, or a path does not fit). No falcon bank listed: `pin` itself.
 * omng_gpio.c (one copy: as a static inline here GCC kept one out-of-line copy per applet; W1355, TASKS #792 O2) */
long omng_gpio_num_at(const char *root, u32 pin);
long omng_gpio_num(u32 pin);   /* = omng_gpio_num_at("", pin) */

#endif
