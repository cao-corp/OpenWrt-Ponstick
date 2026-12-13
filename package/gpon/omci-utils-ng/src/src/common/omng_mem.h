/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_mem.h — THE UNIT'S MEMORY BUDGET: the MemAvailable levels every elastic /tmp writer of the image respects (TASKS #636; the
 * numbers W831 measured, port_scoping/a4_specs/W831_636_tmp_budget.md §3; this header since W832, 2026-10-21).
 * The stick's /tmp is RAM (tmpfs, no swap, 58,464 kB managed under 16 KiB pages). When MemAvailable falls to ~8 MB during a burst
 * of on-demand work (the MIB page's producer, the Connection assistant, a firewall reload, LuCI's pages, at once) the page cache
 * thrashes, procd misses the watchdog and the unit resets (W822, W824, W831). Two writers can grow /tmp without bound in
 * principle, and both yield to these levels (the logger to OMNG_MEM_YIELD_KB and requests, the capture to the reserve and floor):
 *   · the logger, pon_watch (gpon-pon-watch, its own package): its tree gives memory back (MEM_FLOOR_KB / MEM_STEP_KB /
 *     MEM_BACK_KB in pon_watch.c — a DOCUMENTED DUPLICATE of the numbers below: that package builds alone from its own src/ and
 *     includes nothing of omci-utils-ng; tools/mem_budget_check.py, run by `make test-omcid`, fails when the copies differ);
 *   · OUR omcid's capture of an OLT-pushed firmware image (TASKS #622, D36): omcid_swimage.h's memory rule (W832).
 * The levels (DATA, the bench spare, W831 §3; the live unit has the same kernel, page size and MemTotal):
 *   OMNG_MEM_FLOOR_KB 9104   = 8,400, the HIGHEST MemAvailable minimum of a burst round that ended in a watchdog pre-warning or a
 *                              reset (W822 / W824 / W831 pooled: 17 failing rounds, minima 6,464-8,400) + OMNG_MEM_BACK_KB. Under
 *                              it the unit is where failing rounds were: an elastic writer gives its memory back AT ONCE.
 *   OMNG_MEM_RESERVE_KB 21344 = the floor + 12,240, the LARGEST draw (rest level minus minimum) of a surviving round (64 rounds,
 *                              median 9,072, p90 10,928): a unit RESTING at this level survives the worst burst measured with
 *                              its minimum at the floor. The OLT-image capture's admission (image + this); the logger's rest
 *                              rule until W857 (below).
 *   OMNG_MEM_BACK_KB 704     = MemAvailable's dip below its median on the idle spare (p95 of 90 one-second readings): the
 *                              hysteresis between "under" and "back".
 * TASKS #643 (W857, port_scoping/a4_specs/W857_reactive_yield.md): the logger no longer holds the unit's rest level at the reserve
 * (the bench spare rests under it with no page open, so the logger kept no history at all — W854). It keeps its history AT REST
 * and gives it back on demand: it reads MemAvailable once a second and deletes history while a reading is under
 *   OMNG_MEM_YIELD_KB 16416  = the floor + OMNG_MEM_STEP_KB.
 *   OMNG_MEM_STEP_KB 7312    = the LARGEST fall of MemAvailable within 3.3 s over 76 burst rounds of mem_burst.py on the spare
 *                              (rest 13.6-26.0 MB, draws 2.6-9.4 MB; r659's tools) — 3.3 s because the longest gap measured between
 *                              two of the logger's own readings during a burst was 3,282 ms. A burst arrives as a STEP (each job
 *                              alone draws 68-110 % of its memory within one second, so a margin of "one 5-s tick's drop" would be
 *                              the whole draw — the reserve again): what the step needs must already be free, the rest of the draw
 *                              the logger follows second by second.
 *   and ON REQUEST: a program about to take a lot of /tmp at once asks the logger first (omng_yield.h) — OUR omcid before a capture:
 *   the RESERVE stays the capture's admission level (a capture cannot give itself back in steps), but it now counts what the
 *   logger gave back. */
#ifndef OMNG_MEM_H
#define OMNG_MEM_H

#define OMNG_MEM_FLOOR_KB   9104u
#define OMNG_MEM_RESERVE_KB 21344u
#define OMNG_MEM_BACK_KB    704u
#define OMNG_MEM_STEP_KB    7312u
#define OMNG_MEM_YIELD_KB   (OMNG_MEM_FLOOR_KB + OMNG_MEM_STEP_KB)

#endif
