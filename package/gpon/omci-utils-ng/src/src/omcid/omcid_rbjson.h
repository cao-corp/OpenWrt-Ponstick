/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_rbjson.h — the reply / event builder (sysglue/omcid_rb.h) as JSON TEXT into a strbuf. PURE tier (host + mips).
 *
 * ONE renderer per document (W906, TASKS #658 / W901 F10): every member of omcid.json's `omcid` section is rendered once,
 * through struct omcid_rb_ops — into a blob_buf for the ubus `status` reply (sysglue/ubus_glue.c), into JSON text with this
 * backend for the file (omcid_main.c doc_write, the mibequiv fixture) and for the host unit tests. Until W906 the section was
 * rendered as text and `status` parsed that text back with a private JSON reader.
 *
 * The text is compact (no white space), keys and strings through omng_json_key / omng_json_str (the omci-ng/1 envelope's own
 * escaping), numbers as printf's %u / %d / %llu, hex lowercase without separators, null for null. A name given inside an array
 * is ignored (the builder's contract: NULL there). Nesting deeper than OMCID_RBJSON_DEPTH is not rendered (the strbuf is marked
 * overflowed). */
#ifndef OMCID_RBJSON_H
#define OMCID_RBJSON_H
#include "base/base.h"
#include "str/str.h"
#include "sysglue/omcid_rb.h"

#define OMCID_RBJSON_DEPTH 24u

struct omcid_rbjson {
	strbuf *sb;
	u32 depth;
	bool first[OMCID_RBJSON_DEPTH];
	bool array[OMCID_RBJSON_DEPTH];
	struct omcid_rb_ops ops;      /* .u = this */
};

/* start a builder on sb at its end: `after_member` = sb already holds a member of the enclosing object (the next one starts
 * with a comma), else the first value written is the first member. The members written go straight into the enclosing object
 * (the caller writes its braces, or opens a table). Returns &j->ops. */
const struct omcid_rb_ops *omcid_rbjson_init(struct omcid_rbjson *j, strbuf *sb, bool after_member);

#endif
