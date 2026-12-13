/* SPDX-License-Identifier: GPL-2.0-only */
/*@ secret_set.c — TEST ONLY (W813, 2026-10-18): prints the per-attribute credential rule (src/common/omci_cred.h; omio.h's until
 * TASKS #632 step 3), compiled, so the copies of it
 * that are not C (mib.uc SECRET_ALL / SECRET_ATTRS; tester_report.py cred_attr — a superset since D38/W815) and the one that lives
 * in another tree (pon_watch.c cred_attr) can be compared with THE rule rather than with a regex over its text.
 * Built and run by src/mib/test/mib_test.py `secret set` (host cc, -I a directory that may hold a MUTATED omci_cred.h first).
 *
 *   whole C        class C: every attribute (omio_tr_whole)
 *   walked C K     class C is walked (omio_tr_layout); K = the attributes it knows (hex, bit 15 = attribute 1)
 *   s C A          attribute A (1-16) of class C is secret (omio_secret_attr)
 *
 * Over every class 0-65535. rc 0. */
#include <stdio.h>
#include "omci_cred.h"
#include "base/base.h"

int main(void)
{
	for (u32 c = 0; c < 65536u; c++) {
		u32 sec, known;
		if (omio_tr_whole(c))
			printf("whole %u\n", c);
		if (omio_tr_layout(c, &sec, &known))
			printf("walked %u %04x\n", c, known);
		for (u32 a = 1; a <= 16u; a++)
			if (omio_secret_attr(c, a))
				printf("s %u %u\n", c, a);
	}
	return 0;
}
