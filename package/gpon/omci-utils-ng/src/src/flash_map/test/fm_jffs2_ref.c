/* SPDX-License-Identifier: GPL-2.0-only */
/*@ fm_jffs2_ref.c — TEST ONLY: OpenWrt's own mtd JFFS2 generator (package/system/mtd/src/jffs2.c, linked unchanged) driven the way
 * `mtd -j FILE write - <slot>` drives it when its write loop meets the image's 0xdeadc0de block: mtd_replace_jffs2(mtd, fd, e,
 * FILE). This file stands in for mtd.c: the erase is a no-op on a regular file, no block is bad.
 *   fm_jffs2_ref <archive> <out>   -> <out> = the bytes mtd writes at that block (W950 test-flash_map-jffs2) */
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <fcntl.h>
#include <unistd.h>
#include "mtd.h"

int quiet = 2;
int mtdsize = 16 << 20;
int erasesize = 65536;
uint32_t opt_trxmagic;

int mtd_block_is_bad(int fd, int offset) { (void)fd; (void)offset; return 0; }
int mtd_erase_block(int fd, int offset) { (void)fd; (void)offset; return 0; }
int mtd_check_open(const char *mtd, bool write_mode) { (void)mtd; (void)write_mode; return -1; }

int main(int argc, char **argv)
{
	if (argc != 3) return 2;
	int fd = open(argv[2], O_RDWR | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) return 2;
	int n = mtd_replace_jffs2("ref", fd, 0, argv[1]);
	close(fd);
	return n > 0 ? 0 : 1;
}
