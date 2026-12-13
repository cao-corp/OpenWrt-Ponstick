/* SPDX-License-Identifier: GPL-2.0-only */
/*@ co_stall.h — what a stalled omcid was doing, saved before the restart that ends it (TASKS #583, W740).
 *
 * The 2026-10-08 live boot (r635): omcid stopped taking the OLT's OMCI messages ~51 s after boot and was killed ~3 min
 * later; nothing of its state survived, so the cause could not be named. config_onu's stall restarts (the monitor's
 * `monitor-fifo_overflow` / `monitor-omcid_stuck`) and `config_onu omcid_capture` now write, BEFORE anything stops omcid:
 *   <dir>/omcid_stall.txt   per thread: name, state, CPU, scheduling, CPU time, signal masks, kernel wait point, syscall,
 *                           kernel stack (when the kernel has one to show) and the CODE addresses found on its user stack
 *                           (a word is written only when it points into an executable mapping, as <file>+0x<offset>; no
 *                           other memory word is ever written, so the file holds no OMCI data and may leave the unit);
 *                           the executable mappings; the open descriptors' targets.
 *   <dir>/omcid_stall.trace a byte copy of omcid's OMCI log (/var/run/omci-ng/omci.log, TASKS #632 N2.6 — lib_hook's ring
 *                           /var/run/omci-ng/trace until then; mode 0600: it keeps credentials, marked; `omci_trace --file
 *                           <it> --mask` prints it masked — omci_trace reads either format).
 * The previous pair is kept as omcid_stall.1.txt / omcid_stall.1.trace.
 * co_stall.c is the PURE half (parsers and the address naming; unit-tested on the host and on MIPS), co_stall_sys.c
 * reads /proc and writes the files. */
#ifndef CO_STALL_H
#define CO_STALL_H

#include "base/base.h"
#include "str/str.h"

#define CO_STALL_TXT "omcid_stall.txt"
#define CO_STALL_TXT1 "omcid_stall.1.txt"
#define CO_STALL_TRACE "omcid_stall.trace"
#define CO_STALL_TRACE1 "omcid_stall.1.trace"

/* an executable mapping of the process (/proc/<pid>/maps) */
#define CS_MAP_MAX 48
struct cs_map {
	unsigned long lo, hi, off;    /* [lo, hi) and the file offset of lo */
	char name[40];                /* the path's last component; "[anon]" for none, "[vdso]"-style names kept */
};
/* One maps line. Returns true when it parsed; *exec = the mapping is CODE: executable and not writable (perms "r-x"; the
 * executable stacks of this uClibc userland are "rwx" and are data), *stack = a "[stack" mapping. m is filled for every
 * parsed line. */
bool cs_map_parse(const char *line, struct cs_map *m, bool *exec, bool *stack);
/* Append "<name>+0x<off>" for address a when it lies in one of the n mappings (false: in none, nothing appended). */
bool cs_addr(strbuf *sb, const struct cs_map *m, u32 n, unsigned long a);

/* the fields of /proc/<pid>/task/<tid>/stat the capture prints (proc(5) numbering) */
struct cs_stat {
	char state;                   /* 3 */
	unsigned long utime, stime;   /* 14, 15: clock ticks */
	int cpu;                      /* 39 */
	unsigned long rtprio, policy; /* 40, 41 */
};
/* Parse a stat line (the comm may hold spaces and ')'; fields are read after the LAST ')'). */
bool cs_stat_parse(const char *line, struct cs_stat *s);

/* /proc/<pid>/task/<tid>/syscall: "<nr> <a1>..<a6> <sp> <pc>", "-1 <sp> <pc>" (blocked outside a syscall) or "running".
 * Returns true with nr/sp/pc for the first two forms, false for "running" or anything else. */
bool cs_syscall_parse(const char *line, long *nr, unsigned long *sp, unsigned long *pc);

/* Append, from the n native words w (a stack read upwards from sp), at most max code addresses (each a word inside one
 * of the nm mappings) as " <name>+0x<off>", 4 per line after `indent`. Returns how many were appended. */
u32 cs_scan(strbuf *sb, const unsigned long *w, u32 n, const struct cs_map *m, u32 nm, u32 max, const char *indent);

/* co_stall_sys.c: write <dir>/omcid_stall.txt about process `pid` read under <root>/proc ("" on the unit) and copy
 * <root><trace> to <dir>/omcid_stall.trace. Returns 0, or -errno when the text file could not be written (the trace copy
 * is best effort: its failure is a line in the text). */
int co_omcid_stall_capture(const char *root, int pid, const char *why, const char *dir, const char *trace);

#endif
