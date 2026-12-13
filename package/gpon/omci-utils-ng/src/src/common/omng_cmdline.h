/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_cmdline.h — the ONE model of the vendor scripts' read of the kernel command line (W908, #658 F-K):
 *
 *     awk 'BEGIN{RS=" ";FS="="} $1 == "KEY" {print $2}' /proc/cmdline       captured by $(…)
 *
 * U-Boot's addmisc / addip put ethaddr=, ip=, machtype=… there; config_onu's boot (the SPTC serial fallback, the LCT address),
 * its LCT MAC, `config_onu mac`, unit_env and the monitor's restore read them through this function. Until W908 config_onu
 * carried two models of the same line (the boot's: every record; the knobs': the first record, cut at a tab) and one boot read
 * ethaddr through both.
 *
 * The rule (awk, verified against the real awk by boot/test/cb_vectors.py): the text is split into records at every ' ' (the
 * last record keeps the file's newline); a record whose field 1 (the text before its first '=') is exactly KEY prints its field
 * 2 (the text between the first and the second '=', a tab or a newline inside it kept), "" when it has no '='; the printed
 * lines are joined by '\n' and the trailing newlines removed ($(…)'s rule). Returns true when at least one record is named
 * KEY. `out` (cap >= 1) is always terminated; a value longer than cap-1 is cut. PURE. */
#ifndef OMNG_CMDLINE_H
#define OMNG_CMDLINE_H

#include <stdbool.h>
#include <stddef.h>

bool omng_cmdline_get(const char *cmdline, const char *key, char *out, size_t cap);

#endif
