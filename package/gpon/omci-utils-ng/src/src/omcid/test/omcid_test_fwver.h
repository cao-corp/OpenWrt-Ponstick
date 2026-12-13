/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test_fwver.h — the synthetic cramfs the version-reader tests build (test/omcid_test_fwver.c builds it; the End's
 * end-to-end checks in test/omcid_test_swdl.c push one through a whole download). Never a tester's image: every byte is made
 * here, in either byte order. */
#ifndef OMCID_TEST_FWVER_H
#define OMCID_TEST_FWVER_H

#include "omcid.h"
#include "base/base.h"

struct fwt_opt {
	bool big;                 /* big-endian (the tester's CIG image) or little-endian */
	u32  prefix;              /* bytes of container before the filesystem (a tar header, a vendor header) */
	bool pad;                 /* mkcramfs -p: 512 zero bytes, the superblock at 512, the root at 512 + 76 */
	const char *cfg;          /* /etc/sys.cfg's text (stored-deflate zlib blocks of 4 KiB) */
	u32  cfglen;              /* its length (0: strlen) */
	const u8 *zblk;           /* or ONE real zlib block (zlen bytes) inflating to zplain bytes */
	u32  zlen, zplain;
	bool no_etc;              /* the root has no "etc" */
	u32  cfg_mode;            /* sys.cfg's mode (0: a regular file 0100644) */
	u32  decoys;              /* entries in /etc before sys.cfg */
	u32  gap;                 /* filler bytes (another file's data) before sys.cfg's data: past the stream's head */ /*@ W850 */
	bool cfg_first;           /* sys.cfg's data BEFORE /etc's entries (gap bytes before each): a backward reference, which
	                             mkcramfs never writes — the stream's "stream_passed" case */ /*@ W850 */
};
/* build into out (cap bytes); the image's length (0: it did not fit). *cfg_ino / *cfg_tab (may be NULL) receive the image
 * offsets of sys.cfg's inode and of its block-pointer table, for the malformation cases */
u32 fwt_build(u8 *out, u32 cap, const struct fwt_opt *o, u32 *cfg_ino, u32 *cfg_tab);
/* the version the default sys.cfg carries, and that text */
#define FWT_SWVER "3FE49717AOCK38"
extern const char fwt_cfg_default[];

#endif
