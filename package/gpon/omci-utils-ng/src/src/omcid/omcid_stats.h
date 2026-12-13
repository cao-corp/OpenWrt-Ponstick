/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_stats.h — TASKS #632 N2.7 (W828): OUR omcid's OMCI COUNTERS DOCUMENT, /var/run/omci-ng/omci_stats.json (tool `omci_stats`,
 * STATUS_SCHEMA §27; omcid_sys_stats.c, MIPS). Until N2.7 these were omci_ngd's ngd.json `omci` section, read by omci_ngd from the
 * in-process hook's stats page at its 2-s tick; since N2.7 the producer of the counters publishes them: the same object
 * (ngd_pure.c ngd_omci_json — one renderer), the same refusal tally (#592, ngd_tally_*) — read at every refused answer omcid sends
 * and at every OLT MIB reset, so the 16-slot ring never overruns between two reads. The one source of the counters: ngd.json's
 * neutral copy is gone (W1224, STATUS_SCHEMA §2 rule 4).
 * The counters themselves are omcid's in-memory struct since TASKS #632 W832 (omcid_hook.h omio_counters; lib_hook's shared stats
 * page /var/run/omci-ng/stats until then): at omcid's start the previous omcid's document of this boot is read back
 * (ngd_omci_parse, byte-exact or not at all) and its counts continue, as the page's did across an omcid restart.
 * WHEN: at omcid's start, then when what it shows moved — at once after a quiet time, at most once every NGD_PUB_MIN_MS (5 s, the
 * rule ngd.json had), the last state within 5 s — and at omcid's orderly end (omcid_stats_flush: the exact final counts, which the
 * next omcid continues from). The stamps are omcid's loop clock in CLOCK_MONOTONIC seconds (omio_counters_clock). */
#ifndef OMCID_STATS_H
#define OMCID_STATS_H

#include "omcid.h"
#include "base/base.h"

#define OMCID_STATS_DOC "/var/run/omci-ng/omci_stats.json"

void omcid_stats_init(void);
/* a refused answer was sent / the OLT's MIB reset arrived: the tally reads the page's error ring now */
void omcid_stats_note(void);
/* the loop's tick: the document when its content moved (rate-limited); returns the next due time (0: nothing pending) */
u64  omcid_stats_tick(u64 now);
/* omcid's orderly end: the document NOW if anything it shows moved (no rate limit) */
void omcid_stats_flush(void);

#endif
