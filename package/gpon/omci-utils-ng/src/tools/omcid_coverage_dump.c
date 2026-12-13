/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_coverage_dump.c — print OUR omcid's ME-class registry for tools/omcid_coverage.py (TASKS #375 coverage ledger).
 *
 * Linked with the PURE tier exactly like build/host/omcid_test (src/omcid/tool.mk), it walks the self-registering group
 * registry (omcid_groups.c) and the generated model fallbacks (omcid_model.c) and prints, per class, every non-NULL
 * hook / action pointer as an OFFSET from omcid_group_count (the binary may be PIE); omcid_coverage.py adds `nm`'s
 * address of omcid_group_count and names each pointer from the same `nm` listing (static functions included).
 *
 *   CLASS <id> <group|fallback> <hook> <+offset hex>
 *   GROUP <name> <nclasses> <ndefault>
 *   END <groups> <classes>
 *
 * Read-only: nothing is initialised, nothing is called through the pointers. */
#include "omcid.h"
#include "omcid_table.h"
#include <stdio.h>
#include <stdint.h>
#include "base/base.h"
#include <sys/socket.h>

static intptr_t base_addr(void) { return (intptr_t)(uintptr_t)&omcid_group_count; }

static void hook(u16 id, const char *grp, const char *name, const void *fn)
{
	if (fn)
		printf("CLASS %u %s %s %lx\n", (unsigned)id, grp, name, (unsigned long)((intptr_t)(uintptr_t)fn - base_addr()));
}

#define FN(p) ((const void *)(uintptr_t)(p))

static void dump_class(const struct me_class *c, const char *grp)
{
	char nm[16];
	printf("CLASS %u %s present 0\n", (unsigned)c->class_id, grp);
	hook(c->class_id, grp, "init", FN(c->init));
	hook(c->class_id, grp, "init_ex", FN(c->init_ex));
	hook(c->class_id, grp, "shutdown", FN(c->shutdown));
	hook(c->class_id, grp, "shutdown_ex", FN(c->shutdown_ex));
	hook(c->class_id, grp, "validate", FN(c->validate));
	hook(c->class_id, grp, "validate_ex", FN(c->validate_ex));
	hook(c->class_id, grp, "update", FN(c->update));
	hook(c->class_id, grp, "update_ex", FN(c->update_ex));
	hook(c->class_id, grp, "data_read", FN(c->data_read));
	if (c->tbl) {
		hook(c->class_id, grp, "tbl.copy", FN(c->tbl->copy));
		hook(c->class_id, grp, "tbl.update", FN(c->tbl->update));
		hook(c->class_id, grp, "tbl.ops", FN(c->tbl->ops));
	}
	for (u32 a = 0; a < OMCI_ACTIONS_NUM; a++) {
		snprintf(nm, sizeof nm, "act%u", (unsigned)a);
		hook(c->class_id, grp, nm, FN(c->actions[a]));
	}
}

int main(void)
{
	u32 ng = omcid_group_count(), ncls = 0;
	for (u32 g = 0; g < ng; g++) {
		const struct omcid_group *grp = omcid_group_at(g);
		printf("GROUP %s %u %u\n", grp->name, (unsigned)grp->nclasses, (unsigned)grp->ndefault);
		for (u32 i = 0; i < grp->nclasses; i++, ncls++)
			dump_class(grp->classes[i], grp->name);
	}
	for (u32 i = 0; i < omcid_model_nclasses; i++, ncls++)
		if (omcid_model_classes[i].fallback)
			dump_class(omcid_model_classes[i].fallback, "fallback");
	printf("END %u %u\n", (unsigned)ng, (unsigned)ncls);
	return 0;
}
