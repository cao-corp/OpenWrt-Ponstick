/* SPDX-License-Identifier: GPL-2.0-only */
/*@ slot_inspect.c — `omng slot_inspect [--slot N] [--timeout-ms MS] <device>`: what is on a flash slot, as one omci-ng/1
 * JSON document on stdout (tool `slot_inspect`, STATUS_SCHEMA.md §13). TASKS #498 phase 4, DESIGN_LIVE_PAGES_498.md §17.1.
 *
 * READ-ONLY by construction: the device is opened O_RDONLY (the only open of it), read with pread; the program writes
 * nothing but stdout/stderr (no file, no ioctl, no mount). On the unit the device is the slot's mtd CHAR device
 * (/dev/mtdN), so the running slot can be inspected too: its flash, never the mounted rootfs.
 * Bounded: all memory is one anonymous mapping of SI_MEM_TOTAL (untouched pages cost nothing); time is bounded by
 * --timeout-ms (default 50000; the rpcd plugin also runs it under `timeout 60`): past it, the document is printed with
 * what was read and the error "timeout".
 * rc: 0 a document was printed (it may carry errors: a missing device is "open_failed" IN the document, rc 0 — by design,
 * the rpcd reader takes the reason from the document; W855/W858) · 1 the document could not be rendered · 2 usage. */
#include "si.h"
#include "omng_status.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/mman.h>




static void usage_fd(int fd)
{
	io_write_str(fd, "usage: slot_inspect [--slot 0|1] [--timeout-ms MS] <device>\n"
	                 "  one JSON document (omci-ng/1, tool slot_inspect) on stdout; the device is only read\n"
	                 "  exit 0 when a document was printed - a device that cannot be read is an error INSIDE it\n"
	                 "  (\"errors\": open_failed, timeout, ...); exit 1 the document could not be written, 2 a usage error\n");
}

/*@ W855: a usage error names what was wrong (it printed only the usage); --help is the usage on stdout, rc 0 */
static int bad(const char *what, const char *arg)
{
	dprintf(2, "slot_inspect: %s '%s'\n", what, arg);
	usage_fd(2);
	return 2;
}

int main(int argc, char **argv, char **envp)
{
	u64 t0 = mono_ms();
	s32 slot = -1;
	u32 timeout_ms = 50000;
	const char *devpath = NULL;
	for (int i = 1; i < argc; i++) {
		if (str_eq(argv[i], "--slot") && i + 1 < argc) {
			u32 v;
			if (parse_u32_full(argv[++i], 10, &v) < 0 || v > 1) return bad("--slot is 0 or 1, not", argv[i]);
			slot = (s32)v;
		} else if (str_eq(argv[i], "--timeout-ms") && i + 1 < argc) {
			if (parse_u32_full(argv[++i], 10, &timeout_ms) < 0 || !timeout_ms)
				return bad("--timeout-ms takes milliseconds 1 or more, not", argv[i]);
		} else if (str_eq(argv[i], "--help") || str_eq(argv[i], "-h")) {
			usage_fd(1);
			return 0;
		} else if (str_eq(argv[i], "--slot") || str_eq(argv[i], "--timeout-ms")) {
			return bad("this option needs a value:", argv[i]);
		} else if (argv[i][0] == '-') {
			return bad("unknown option", argv[i]);
		} else if (devpath) {
			return bad("one device only; also given", argv[i]);
		} else {
			devpath = argv[i];
		}
	}
	if (!devpath) {
		dprintf(2, "slot_inspect: name the flash slot's device, e.g. /dev/mtd5\n");
		usage_fd(2);
		return 2;
	}

	u8 *m = mmap(NULL, SI_MEM_TOTAL, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (m == MAP_FAILED) {
		io_write_str(2, "slot_inspect: out of memory\n");
		return 1;
	}
	struct si_mem mem = { m, m + SI_IN_CAP, m + SI_IN_CAP + SI_OUT_CAP, m + SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP,
	                      m + SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP + SI_META_CAP,
	                      (char *)m + SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP + SI_META_CAP + SI_ARENA_CAP, NULL, 0 };
	static struct si s;
	struct si_dev d = { open(devpath, O_RDONLY | O_CLOEXEC | O_LARGEFILE) };
	struct si_io io = { si_dev_pread, &d, 0, mono_ms, t0 + timeout_ms };
	if (d.fd >= 0) {
		s64 sz = lseek(d.fd, 0, SEEK_END);           /* an mtd char device answers its size (mtdchar_lseek) */
		io.size = sz > 0 ? (u64)sz : 0;
	}
	si_init(&s, &io, &mem);
	if (d.fd < 0) si_error(&s, "open_failed");
	else if (!io.size) si_error(&s, "device_empty");
	else si_inspect(&s);
	if (d.fd >= 0) close(d.fd);

	u64 t1 = mono_ms();
	struct si_cost c = { slot, devpath, (u32)(t1 - t0), omng_cpu_ms(), omng_rss_peak_kb(), getpid(), (u32)((t1 - t0) / 1000u),
	                     (u32)(t1 / 1000u) };
	strbuf sb;
	sb_init(&sb, mem.json, SI_JSON_CAP);
	si_render(&s, &c, &sb);
	if (!sb_ok(&sb)) {
		io_write_str(2, "slot_inspect: the document does not fit\n");
		return 1;
	}
	return io_write_all(1, sb.buf, sb.len) < 0 ? 1 : 0;
}
