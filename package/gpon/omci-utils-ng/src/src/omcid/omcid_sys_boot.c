/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_sys_boot.c — SYS tier: what the module knows of its last reset, for ME 441's latest restart reason (omcid_me_onu3g.c,
 * W1303). Read once per process (the capability caches the code), three sources, each optional:
 *   · U-Boot's reset-cause word 0xBF20000C — the driver CLI `onurg 32 0x1f20000c` on omcid's /dev/onu0 handle (the luci.gpon
 *     REBOOTCAUSE block reads the same word: U-Boot stores 1 power-on · 2 reset pin · 3 watchdog · 4 software · 5 PLOAM ·
 *     6 unknown from SYS1 CPU0RS and the 'LTQ' reboot magic at every boot);
 *   · the previous boot's console kept by ramoops (/sys/fs/pstore/console-ramoops-0, TASKS #565): its last
 *     "omci-ng: reboot requested by <who>:" line names who asked for our reboot (src/common/omng_reboot.c step 2b; omcid for
 *     the OLT's reboot command);
 *     and whether that boot ended in a panic or an oops after it (W1310: the console zone is cleared at every boot, so it is
 *     always the previous boot's; a ramoops dmesg record is NOT read — it survives every warm reboot until a power loss, and
 *     one panic would read as the reason of every later reboot).
 * After a power loss the reserved RAM holds no valid record: no requester, no panic. Nothing known: 0 (unknown). */
#include "omcid.h"
#include "omcid_onu3g.h"
#include "base/base.h"
#include "gpon/gpon.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define PSTORE "/sys/fs/pstore"
#define LOG_MAX (64u * 1024u)

static bool reg_read(int fd, u32 addr, u32 *v)
{
	static char buf[GPON_CLI_BUF];
	struct gpon_exchange x;
	int n = snprintf(buf, sizeof buf, "onurg 32 0x%x ", (unsigned)addr);
	if (fd < 0 || n <= 0)
		return false;
	x.error = -1;
	x.length = (u32)n;
	x.p_data = buf;
	if (ioctl(fd, GPON_FIO_ONU_CLI, &x) < 0 || x.error != 0 || x.length == 0 || x.length > GPON_CLI_BUF)
		return false;
	buf[x.length - 1] = 0;
	buf[GPON_CLI_BUF - 1] = 0;
	return omcid_boot_parse_reg(buf, v);
}

/* the file's first LOG_MAX bytes into a static buffer; its length, 0 = none */
static u32 slurp(const char *path, char **out)
{
	static char buf[LOG_MAX];
	int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW, 0);
	u32 n = 0;
	if (fd < 0)
		return 0;
	while (n < sizeof buf) {
		ssize_t r = read(fd, buf + n, sizeof buf - n);
		if (r <= 0)
			break;
		n += (u32)r;
	}
	close(fd);
	*out = buf;
	return n;
}

bool omcid_sys_boot_facts(struct omci_ctx *ctx, struct omcid_onu3g_boot *b)
{
	u32 v = 0, n;
	char *t = NULL;
	memset(b, 0, sizeof *b);
	if (ctx && reg_read(ctx->onu_fd, 0x1f20000cu, &v) && v >= 1u && v <= 6u)
		b->uboot = (u8)v;
	if ((n = slurp(PSTORE "/console-ramoops-0", &t)) != 0) {
		(void)omcid_boot_parse_who(t, n, b->who, sizeof b->who);
		b->panic = omcid_boot_parse_panic(t, n);
	}
	return true;
}
