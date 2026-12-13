/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_build.h — which build of omci-utils-ng this program is: the line `-v` (and `-h`'s first line) prints. */
/*@ omng_build.h, the reasons and the record:
 *
 * WHY (2026-10-23, a tester on r657): `omcid -v` printed stock2's "OMCI daemon v7.5.1 (compiled on Oct 18 2023 …)" and its
 * compiled-in Huawei version constants, and gtop / otop / gexdump their vendor banners ("V7.5.1.0 (compiled on Mar 21 2022
 * …)", "… Copyright 2017, Intel Corporation - Testpatch …") — true of the vendor's binaries, not of ours.
 *
 * WHAT: the first line of OMNG_BUILD_RECORD, which the omci-utils-ng package build writes and installs beside the programs
 * (package/gpon/omci-utils-ng Build/Prepare: "omci-utils-ng <version>-r<release> from git <commit> (tree <tree>)"). Read at
 * run time, so a commit does not change the programs' bytes. Missing (a test root, a hand-copied binary) = NULL, and the
 * caller says the record is missing — it never invents a version. */
#ifndef OMNG_BUILD_H
#define OMNG_BUILD_H

#include "io/io.h"
#include <stddef.h>

#define OMNG_BUILD_RECORD "/usr/share/omci-ng/SOURCE"

/* the record's first line, control characters made spaces; NULL when the file is missing or empty. Read once per process. */
static inline const char *omng_build_record(void)
{
	static char rec[1024];
	static int done;
	if (!done) {
		long n = io_read_file(OMNG_BUILD_RECORD, rec, sizeof rec);
		size_t i = 0;
		done = 1;
		if (n <= 0) {
			rec[0] = 0;
		} else {
			while (rec[i] && rec[i] != '\n')
				i++;
			rec[i] = 0;
			for (size_t k = 0; k < i; k++)
				if ((unsigned char)rec[k] < 0x20 || rec[k] == 0x7f)
					rec[k] = ' ';
		}
	}
	return rec[0] ? rec : NULL;
}

#endif
