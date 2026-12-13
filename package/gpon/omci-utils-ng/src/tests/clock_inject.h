/* SPDX-License-Identifier: GPL-2.0-only */
/*@ clock_inject.h — force-included ONLY into the test copy of lib/mono/mono.c that build/mips/clock_fail links
 * (REVIEW_RT_ENV F7 regression, after W487's f9/inject_clock.h): every clock_gettime fails with ENOSYS, i.e. what a
 * kernel without the clock answers (lib/mono/mono.c MONO_TEST_NO_CLOCK). */
#define MONO_TEST_NO_CLOCK 1
