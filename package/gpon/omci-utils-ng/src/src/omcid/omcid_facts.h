/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_facts.h — the members of omcid.json's (and `status`'s) `detect` table (STATUS_SCHEMA §24), through the reply builder
 * (sysglue/omcid_rb.h). PURE tier: the state is handed in — the daemon's (omcid_sys_detect.c) and the host document builder's
 * start state (mibequiv/mibdump.c, test-omcid-json's schema check) — so both render with ONE renderer (W906, W901 F10). The pure
 * machine (src/omcid/pol/pol_det.c) keeps the state; this file says how omcid's document shows it. (TASKS #672, W975: the
 * `recipe_cycle` table went with the recipe executor and its triggers.) */
#ifndef OMCID_FACTS_H
#define OMCID_FACTS_H
#include "base/base.h"
#include "sysglue/omcid_rb.h"
#include "pol/pol_det.h"

/*@ detect's members: the engine's detectors (TASKS #632 N2.7) */
void omcid_detect_render(const struct omcid_rb_ops *rb, const struct pol_det *d);

#endif
