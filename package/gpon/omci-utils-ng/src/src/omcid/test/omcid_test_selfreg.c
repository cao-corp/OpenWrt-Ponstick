/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_selfreg.c — the positive control of OMCID_UTEST (2026-10-13 refactor): a test registered only through
 * the "omcid_utests" section. main() counts the registered tests it ran and FAILS if it ran none, so a registry that
 * --gc-sections dropped (or a broken __start_/__stop_ walk) cannot pass silently. Also the template a handler group's
 * own test/omcid_test_<group>.c copies. */
#include "omcid_test.h"
#include "base/base.h"
#include <string.h>

static void t_selfreg(void)
{
	expect(1, "selfreg: a test registered with OMCID_UTEST ran");
}
OMCID_UTEST(t_selfreg);

/* the two device seams: omci_api_issue reaches /dev/onu0's hook, omci_api_issue_optic /dev/optic0's — a group that
 * needs the optic driver (ANI-G) asserts on cap_ev.dev, so the two hooks must never be swapped or merged */
static void t_issue_seams(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u32 w = 0x11223344u;
	memset(&mib, 0, sizeof mib);
	cap_ctx(&ctx, &mib, &cap);
	omci_api_issue(&ctx, 0x80040001u, &w, sizeof w);
	omci_api_issue_optic(&ctx, 0x80040002u, &w, sizeof w);
	expect(cap.n == 2, "seams: two ioctls captured");
	expect(cap.ev[0].dev == CAP_ONU && cap.ev[0].cmd == 0x80040001u, "seams: omci_api_issue -> /dev/onu0 hook");
	expect(cap.ev[1].dev == CAP_OPTIC && cap.ev[1].cmd == 0x80040002u, "seams: omci_api_issue_optic -> /dev/optic0 hook");
}
OMCID_UTEST(t_issue_seams);
