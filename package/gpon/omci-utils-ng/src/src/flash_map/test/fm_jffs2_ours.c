/* SPDX-License-Identifier: GPL-2.0-only */
/*@ fm_jffs2_ours.c — TEST ONLY: fm_core.c's JFFS2 settings image of a file, with the file's own stat (mode and times) as `mtd -j`
 * takes them (W950 test-flash_map-jffs2).
 *   fm_jffs2_ours <archive> <out> */
#include "fm.h"
#include "io/io.h"
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

static u8 data[FM_ARCHIVE_MAX], img[(FM_STASH_BLOCKS + 3) * FM_BLOCK];

int main(int argc, char **argv)
{
	struct stat st;
	if (argc != 3 || stat(argv[1], &st) || st.st_size > (off_t)sizeof data) return 2;
	int fd = open(argv[1], O_RDONLY);
	if (fd < 0 || io_read_full(fd, data, (size_t)st.st_size) != (long)st.st_size) return 2;
	close(fd);
	struct fm_file f = { data, (u32)st.st_size, (u32)st.st_mode, (u32)st.st_mtime, (u32)st.st_ctime, (u32)st.st_atime };
	u32 n = fm_jffs2_build(&f, img, sizeof img);
	if (!n || n != fm_jffs2_len((u32)st.st_size)) return 1;
	fd = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0 || io_write_all(fd, img, n) != (long)n) return 2;
	close(fd);
	return 0;
}
