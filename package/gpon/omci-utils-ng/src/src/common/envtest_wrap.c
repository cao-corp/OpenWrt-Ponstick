/* SPDX-License-Identifier: GPL-2.0-only */
/* envtest_wrap.c — TEST ONLY (W1368): two things another writer or a failing read can do to an env writer, made to happen at the
 * one moment that matters, on a FILE env in a test chroot. Linked into test builds with
 *   -Wl,--wrap=omng_uenv_open -Wl,--wrap=uenv_getvar -Wl,--wrap=omng_uenv_write -Wl,--wrap=io_write_all
 * (envguard_mon, config_onu.envtest); never into a shipped program. Each trigger is a file in the chroot, consumed when it fires
 * (so it fires once, in whichever process of the test reaches it first):
 *   /tmp/envtest.failopen   the next omng_uenv_open fails (-ETIMEDOUT: the lock not obtained) — a read that FAILS
 *   /tmp/envtest.noeth      the next uenv_getvar(…, "ethaddr") answers NULL — a read that gives no MAC
 *   /tmp/envtest.swap       at the next omng_uenv_write, /dev/envfile.alt replaces /dev/envfile (another writer's change,
 *                           completed before this write's lock), and the env the caller holds is opened again — the read the
 *                           write would have made had the change come a moment earlier. Whatever the caller decided from an
 *                           EARLIER read is now stale; only a decision the write makes on its own read sees the change.
 * and two that stay until removed:
 *   /tmp/envtest.failwrite  every io_write_all of a whole env image fails (-EIO) — after the target copy's erase: a write that
 *                           FAILED having touched the media (the one outcome a monitor counts in env_failures)
 *   /tmp/envtest.readcfg    every omng_uenv_open of /etc/fw_env.config reads /etc/fw_env.read instead — the test's FILE pair,
 *                           while /etc/fw_env.config itself names a CHARACTER device (a host /dev/zero bound into the chroot):
 *                           what omng_env.h 7. sees is the unit's case (an env on an MTD char device), what the reads and a
 *                           write reach is a file the test can inspect (an MTD char device cannot be opened in a chroot:
 *                           uenv's MTDIO_GETINFO). A child the parent should not have started then shows as a WRITE.
 * Each firing appends one line to /tmp/envtest.log (a case whose trigger never fired is a broken probe). */
#include "omng_env.h"
#include "io/io.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int __real_omng_uenv_open(struct omng_uenv *x, const char *cfg, const char *lock, u32 uenv_flags, bool writer, u32 lock_ms,
			  const char *tag);
const char *__real_uenv_getvar(const struct uenv *e, const char *name);
int __real_omng_uenv_write(struct omng_uenv *x, const char *const *names, const char *const *values, u32 n,
			   struct omng_uenv_wr *w);
int __wrap_omng_uenv_open(struct omng_uenv *x, const char *cfg, const char *lock, u32 uenv_flags, bool writer, u32 lock_ms,
			  const char *tag);
const char *__wrap_uenv_getvar(const struct uenv *e, const char *name);
int __wrap_omng_uenv_write(struct omng_uenv *x, const char *const *names, const char *const *values, u32 n,
			   struct omng_uenv_wr *w);

long __real_io_write_all(int fd, const void *buf, size_t n);
long __wrap_io_write_all(int fd, const void *buf, size_t n);
long __wrap_io_write_all(int fd, const void *buf, size_t n)
{
	if (n >= 4096 && access("/tmp/envtest.failwrite", F_OK) == 0) return -EIO;   /* a whole env image, never a flag byte */
	return __real_io_write_all(fd, buf, n);
}

static bool fire(const char *flag, const char *what)
{
	if (unlink(flag)) return false;
	int fd = open("/tmp/envtest.log", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd >= 0) {
		dprintf(fd, "%s\n", what);
		close(fd);
	}
	return true;
}

int __wrap_omng_uenv_open(struct omng_uenv *x, const char *cfg, const char *lock, u32 uenv_flags, bool writer, u32 lock_ms,
			  const char *tag)
{
	if (fire("/tmp/envtest.failopen", "failopen")) return -ETIMEDOUT;
	if (!cfg && access("/tmp/envtest.readcfg", F_OK) == 0) cfg = "/etc/fw_env.read";
	return __real_omng_uenv_open(x, cfg, lock, uenv_flags, writer, lock_ms, tag);
}

const char *__wrap_uenv_getvar(const struct uenv *e, const char *name)
{
	if (name && !strcmp(name, "ethaddr") && fire("/tmp/envtest.noeth", "noeth")) return NULL;
	return __real_uenv_getvar(e, name);
}

int __wrap_omng_uenv_write(struct omng_uenv *x, const char *const *names, const char *const *values, u32 n,
			   struct omng_uenv_wr *w)
{
	if (fire("/tmp/envtest.swap", "swap")) {
		u32 fl = x->e.flags & ~(u32)UENV_NO_LOCK;
		int r = rename("/dev/envfile.alt", "/dev/envfile") ? -EIO : __wrap_omng_uenv_open(x, NULL, NULL, fl, true,
												  OMNG_UENV_RT_LOCK, NULL);
		if (r) {
			w->step = OMNG_UENV_WR_REFUSED;           /* the probe broke: reported as nothing written */
			return r;
		}
	}
	return __real_omng_uenv_write(x, names, values, n, w);
}
