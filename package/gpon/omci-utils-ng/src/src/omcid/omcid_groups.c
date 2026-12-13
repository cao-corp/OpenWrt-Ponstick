/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_groups.c — the self-registering ME-group registry (TASKS #375, 2026-10-13 refactor).
 *
 * Each handler group registers ONE pointer with OMCID_GROUP() in its own .c; the linker gathers them in the
 * "omcid_groups" section and this file walks __start_/__stop_omcid_groups. Nothing here names a group, so a new
 * group never edits this file, omcid.h, omcid_mib.c or tool.mk (DESIGN_OMCID_BUILD.md §11, the parallel waves).
 * INFERENCE (the mechanism): GNU ld keeps a C-identifier-named section that a __start_/__stop_ symbol references even
 * under --gc-sections (the default `-z nostart-stop-gc`); the `used` attribute keeps the compiler from dropping the
 * entries; GCC's ASan skips globals in a user section (asan_protect_global), so the host test sees no redzone gaps.
 * The registry walk is proven by test t_registry (every expected class found, no duplicate class id).
 */
#include "omcid.h"
#include "base/base.h"

extern const struct omcid_group *const __start_omcid_groups[] __attribute__((weak));
extern const struct omcid_group *const __stop_omcid_groups[] __attribute__((weak));

u32 omcid_group_count(void)
{
	if (!__start_omcid_groups || !__stop_omcid_groups)
		return 0;
	return (u32)(__stop_omcid_groups - __start_omcid_groups);
}

const struct omcid_group *omcid_group_at(u32 i)
{
	return i < omcid_group_count() ? __start_omcid_groups[i] : NULL;
}

const struct me_class *omci_me_class_find(u16 class_id)
{
	for (u32 g = 0; g < omcid_group_count(); g++) {
		const struct omcid_group *grp = __start_omcid_groups[g];
		for (u32 i = 0; i < grp->nclasses; i++)
			if (grp->classes[i]->class_id == class_id)
				return grp->classes[i];
	}
	return NULL;
}

bool omcid_class_is_capability(u16 class_id)
{
	for (u32 g = 0; g < omcid_group_count(); g++) {
		const struct omcid_group *grp = __start_omcid_groups[g];
		for (u32 i = 0; i < grp->nclasses; i++)
			if (grp->classes[i]->class_id == class_id)
				return grp->classes[i]->persona_gated;
	}
	return false;
}

void omcid_groups_reset(struct omci_ctx *ctx)
{
	for (u32 g = 0; g < omcid_group_count(); g++)
		if (__start_omcid_groups[g]->reset)
			__start_omcid_groups[g]->reset(ctx);
}
