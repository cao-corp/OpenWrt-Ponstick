/* SPDX-License-Identifier: GPL-2.0-only */
/*@ uboot_inspect.c — `omng uboot_inspect [<device>]`: what U-Boot is on the unit, as one omci-ng/1 JSON document on stdout
 * (tool `uboot_inspect`, STATUS_SCHEMA.md §14). TASKS #531 item 16; notes: port_scoping/omci_utils/IMPL_UBOOT_INSPECT.md.
 * The device defaults to /dev/mtd0 (U-Boot's partition, which our kernel registers READ-ONLY from U-Boot's mtdparts "ro").
 *
 * READ-ONLY by construction: the device is opened O_RDONLY (the only open of it), read with pread; the program writes
 * nothing but stdout/stderr (no file, no ioctl). Bounded: the device is read whole into one anonymous mapping of
 * UI_DEV_CAP (1 MiB; a bigger device is refused, device_too_big), the document goes to a second one of UI_JSON_CAP.
 * Given U-Boot's ENVIRONMENT partition (/dev/mtd1) instead, it refuses it: error env_partition, nothing reported from
 * it, a plain line on stderr (W858 — it used to report the saved settings as U-Boot's default_env).
 * rc: 0 a document was printed (it may carry errors: a missing device is "open_failed" IN the document, rc 0 — by
 * design, the rpcd reader takes the reason from the document; W855/W858) · 1 the document could not be rendered · 2 usage. */
#include "ui.h"
#include "omng_status.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/mman.h>

#define UI_CHUNK (64u << 10)


static void usage_fd(int fd)
{
	io_write_str(fd, "usage: uboot_inspect [<device>]   (default /dev/mtd0, U-Boot's partition)\n"
	                 "  one JSON document (omci-ng/1, tool uboot_inspect) on stdout; the device is only read\n"
	                 "  exit 0 when a document was printed - a device that cannot be read is an error INSIDE it\n"
	                 "  (\"errors\": open_failed, device_empty, ...), as is U-Boot's environment partition (env_partition)\n"
	                 "  exit 1 the document could not be written, 2 a usage error\n");
}

int main(int argc, char **argv, char **envp)
{
	u64 t0 = mono_ms();
	const char *devpath = NULL;
	for (int i = 1; i < argc; i++) {
		if (str_eq(argv[i], "--help") || str_eq(argv[i], "-h")) {           /*@ W855 */
			usage_fd(1);
			return 0;
		}
		if (argv[i][0] == '-' || devpath) {                                   /*@ W855: named */
			dprintf(2, "uboot_inspect: %s '%s'\n", argv[i][0] == '-' ? "unknown option" : "one device only; also given",
				argv[i]);
			usage_fd(2);
			return 2;
		}
		devpath = argv[i];
	}
	if (!devpath) devpath = "/dev/mtd0";

	u8 *m = mmap(NULL, UI_DEV_CAP + UI_JSON_CAP, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (m == MAP_FAILED) {
		io_write_str(2, "uboot_inspect: out of memory\n");
		return 1;
	}
	static struct ui u;
	const char *fail = NULL;
	u64 size = 0;
	u32 got = 0;
	int fd = open(devpath, O_RDONLY | O_CLOEXEC | O_LARGEFILE, 0);
	if (fd < 0) {
		fail = "open_failed";
	} else {
		s64 sz = lseek(fd, 0, SEEK_END);          /* an mtd char device answers its size (mtdchar_lseek) */
		size = sz > 0 ? (u64)sz : 0;
		if (!size) fail = "device_empty";
		else if (size > UI_DEV_CAP) fail = "device_too_big";
		else {
			while (got < size) {
				u32 n = (u32)MIN((u64)UI_CHUNK, size - got);
				long r = io_pread_full(fd, m + got, n, (s64)got);
				if (r != (long)n) {
					fail = "read_failed";
					break;
				}
				got += n;
			}
		}
		close(fd);
	}
	ui_init(&u, m, fail ? 0 : got, size);
	if (fail) ui_error(&u, fail);
	else ui_inspect(&u);
	for (u32 i = 0; i < u.nerr; i++)                 /* said plainly too (the document carries env_partition) */ /*@ W858 */
		if (str_eq(u.err[i], "env_partition"))
			dprintf(2, "uboot_inspect: %s holds U-Boot's saved settings (its environment partition), not U-Boot - "
				   "nothing is reported from it; fw_printenv reads it\n", devpath);

	u64 t1 = mono_ms();
	struct ui_cost c = { devpath, (u32)(t1 - t0), omng_cpu_ms(), omng_rss_peak_kb(), getpid(), (u32)((t1 - t0) / 1000u),
	                     (u32)(t1 / 1000u) };
	strbuf sb;
	sb_init(&sb, (char *)m + UI_DEV_CAP, UI_JSON_CAP);
	ui_render(&u, &c, &sb);
	if (!sb_ok(&sb)) {
		io_write_str(2, "uboot_inspect: the document does not fit\n");
		return 1;
	}
	return io_write_all(1, sb.buf, sb.len) < 0 ? 1 : 0;
}
