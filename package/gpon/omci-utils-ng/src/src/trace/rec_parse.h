/* SPDX-License-Identifier: GPL-2.0-only */
/*@ rec_parse.h — the OMCI recording parser: omci_trace's text (also as pon_watch / tester_report.py scrubbed it) and omci_trace
 * --raw, back into messages with a per-bit "known" mask (rec_parse.c). PURE. Its users: the exec-diff harness's encoder
 * (tools/omcid_exec_diff/trace_bytes.c, the corpus runner's feed) and trace_mkring (src/trace/test). Proved SOUND against the
 * REAL renderers by src/trace/test/rec_parse_test.c.
 * (TASKS #672, W975: it was `omci_rules replay`'s parser, src/rules/replay_parse.c; the rules engine and its replay are deleted,
 *  the parser stays with the recording it reads — the names keep their rp_ prefix.) */
#ifndef REC_PARSE_H
#define REC_PARSE_H

#include "base/base.h"
#include "../common/omci_wire.h"

#define RP_MSG 48u

struct rp_rec {
	u32 seq, clock_s, line;       /* the recording's seq, t=, and the line it came from */
	u8 dir;                       /* 0 down (OLT -> ONU), 1 up */
	u8 flags;                     /* OMIO_TRF_* as recorded (CHANGED / DROPPED / INTERNAL / EXT / TRUNC / SECRET) */
	u16 len;                      /* the message's length (the exchange's length word upstream) */
	u8 msg[RP_MSG];
	u8 known[RP_MSG];             /* per bit: 1 = the recording holds it */
};

/* Parse a recording (text or raw) into recs[0..cap). Returns the count (>= 0), sorted by seq, duplicates dropped; *lines
 * counted, *unparsed = record-shaped lines that did not parse, *values_unparsed = attribute lines whose value was not taken
 * (blanked, masked or of an unknown shape), *format = "text" / "raw" / NULL. */
s32 rp_parse(const char *buf, u32 len, struct rp_rec *recs, u32 cap, u32 *lines, u32 *unparsed, u32 *values_unparsed,
	     const char **format);

#endif
