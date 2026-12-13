/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_facts.c — omcid.json's `detect` members through the reply builder (omcid_facts.h). The member order and the key names
 * are the document's (STATUS_SCHEMA §24). (TASKS #672, W975: `recipe_cycle` went with the recipe executor.) */
#include "omcid_facts.h"

void omcid_detect_render(const struct omcid_rb_ops *rb, const struct pol_det *d)
{
	rb->boolean(rb->u, "down_seen", d->down_seen);
	rb->u32(rb->u, "cycles", d->cycles);
	rb->str(rb->u, "cycle", !d->prov.armed ? "none" : d->prov_fired ? "provisioned" : d->prov.upload ? "uploading" : "reset");
	rb->u32(rb->u, "signatures", d->nsig);
	rb->u32(rb->u, "provisioned", d->n_provisioned);
	rb->u32(rb->u, "refused", d->n_refused);
	rb->u32(rb->u, "refused_fresh", d->n_fresh);
	rb->u32(rb->u, "stalls", d->n_stall);
	rb->u32(rb->u, "stalls_routine", d->n_routine);
	rb->u32(rb->u, "o5_silences", d->n_o5);
}
