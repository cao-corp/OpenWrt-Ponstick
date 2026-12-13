/* SPDX-License-Identifier: GPL-2.0-only */
/*@ wrap_musl.h — the boundary between a test's -Wl,--wrap fake and musl (TASKS #608 (2), W833).
 *
 * The fakes (a fake /dev/onu0, the exec-diff driver model, the hook tests' path redirects) were written against the rt_* wrappers'
 * convention — a result < 0 IS -errno — and wrapped ioctl / open / …. The wrappers are gone: the program calls musl's
 * ioctl / open / … (-1 and errno), so a fake now wraps musl's function. To keep each fake's own logic as it was, it stays a
 * function in the old convention, and these macros make it the musl function and give it the real one in that convention:
 *     static int fake_ioctl(int fd, u32 req, void *arg) { … WM_REAL_IOCTL(fd, req, arg) … return -ENOTTY; }
 *     WM_WRAP_IOCTL(fake_ioctl)
 * WM_REAL_* read errno right after the real call (nothing runs between); WM_WRAP_* set errno from a negative result and return -1.
 * ⚠ musl redirects the time64 functions on 32-bit MIPS (stat -> __stat_time64, clock_gettime -> __clock_gettime64, …): a
 * --wrap of the plain name wraps nothing there — WM_WRAP_STAT wraps __stat_time64 (link with -Wl,--wrap=__stat_time64).
 * The wraps are DEFAULT visibility (WM_VIS): in a DYNAMIC program (OUR omcid, tools/omcid_exec_diff/xdiff.mk) a shared library's
 * own reference to poll / open / … makes ld refuse a hidden __wrap_ ("hidden symbol … is referenced by DSO"); the library's call
 * still binds to libc's at run time (ld --wrap rewrites only the program's objects), so only the program's calls reach the fake. */
#ifndef WRAP_MUSL_H
#define WRAP_MUSL_H

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <sys/stat.h>
#include "base/base.h"

#define WM_VIS __attribute__((visibility("default")))

int __real_ioctl(int fd, int req, ...);
int __real_open(const char *path, int flags, ...);
int __real_close(int fd);
int __real_poll(struct pollfd *fds, nfds_t n, int timeout);
int __real_rename(const char *a, const char *b);
int __real_unlink(const char *a);
int __real_mkdir(const char *a, mode_t mode);
int __real___stat_time64(const char *a, struct stat *st);

static inline int wm_ret(long r)
{
	if (r < 0) {
		errno = (int)-r;
		return -1;
	}
	return (int)r;
}
static inline int wm_neg(long r) { return r < 0 ? -errno : (int)r; }

#define WM_REAL_IOCTL(fd, req, arg) wm_neg(__real_ioctl((fd), (int)(req), (arg)))
#define WM_REAL_OPEN(p, fl, mode) wm_neg(__real_open((p), (fl), (mode)))
#define WM_REAL_CLOSE(fd) wm_neg(__real_close(fd))
#define WM_REAL_POLL(fds, n, t) wm_neg(__real_poll((fds), (nfds_t)(n), (t)))
#define WM_REAL_RENAME(a, b) wm_neg(__real_rename((a), (b)))
#define WM_REAL_UNLINK(a) wm_neg(__real_unlink(a))
#define WM_REAL_MKDIR(a, m) wm_neg(__real_mkdir((a), (mode_t)(m)))
#define WM_REAL_STAT(a, st) wm_neg(__real___stat_time64((a), (st)))

#define WM_WRAP_IOCTL(fake) \
	int __wrap_ioctl(int fd, int req, ...); \
	WM_VIS int __wrap_ioctl(int fd, int req, ...) \
	{ \
		va_list ap_; \
		va_start(ap_, req); \
		void *arg_ = va_arg(ap_, void *); \
		va_end(ap_); \
		return wm_ret(fake(fd, (u32)req, arg_)); \
	}
#define WM_WRAP_OPEN(fake) \
	int __wrap_open(const char *p, int fl, ...); \
	WM_VIS int __wrap_open(const char *p, int fl, ...) \
	{ \
		int mode_ = 0; \
		if (fl & O_CREAT) { \
			va_list ap_; \
			va_start(ap_, fl); \
			mode_ = va_arg(ap_, int); \
			va_end(ap_); \
		} \
		return wm_ret(fake(p, fl, mode_)); \
	}
#define WM_WRAP_CLOSE(fake) \
	int __wrap_close(int fd); \
	WM_VIS int __wrap_close(int fd) { return wm_ret(fake(fd)); }
#define WM_WRAP_POLL(fake) \
	int __wrap_poll(struct pollfd *fds, nfds_t n, int t); \
	WM_VIS int __wrap_poll(struct pollfd *fds, nfds_t n, int t) { return wm_ret(fake(fds, (u32)n, t)); }
#define WM_WRAP_RENAME(fake) \
	int __wrap_rename(const char *a, const char *b); \
	WM_VIS int __wrap_rename(const char *a, const char *b) { return wm_ret(fake(a, b)); }
#define WM_WRAP_UNLINK(fake) \
	int __wrap_unlink(const char *a); \
	WM_VIS int __wrap_unlink(const char *a) { return wm_ret(fake(a)); }
#define WM_WRAP_MKDIR(fake) \
	int __wrap_mkdir(const char *a, mode_t m); \
	WM_VIS int __wrap_mkdir(const char *a, mode_t m) { return wm_ret(fake(a, (int)m)); }
#define WM_WRAP_STAT(fake) \
	int __wrap___stat_time64(const char *a, struct stat *st); \
	WM_VIS int __wrap___stat_time64(const char *a, struct stat *st) { return wm_ret(fake(a, st)); }

#endif
