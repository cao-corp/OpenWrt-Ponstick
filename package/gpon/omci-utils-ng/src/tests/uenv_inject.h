/* SPDX-License-Identifier: GPL-2.0-only */
/*@ uenv_inject.h — force-included (-include) ONLY into the test build of lib/uenv/uenv.c that tests/uenv_fault.c links
 * (REVIEW_RT_ENV F1 regression, after W487's f1/inject.h). It renames every I/O call the write path makes, so the
 * harness can count them, kill the process before any one of them, fail any one (or two), or flip a byte of what a
 * read returned. The rest of uenv.c is compiled unchanged; the shipped library never sees this header.
 * TASKS #608 (2), W833: uenv.c calls musl's open / lseek / write / fsync / ioctl itself (the rt_* wrappers are gone), so
 * those are renamed AFTER the C library's headers are read (an injected one fails as musl's does: -1 and errno EIO); the
 * composites (io_write_all, io_pwrite_all, io_pread_full) keep their -errno. */
#include "base/base.h"
#include "io/io.h"
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
int inj_open(const char *p, int f, ...);
off_t inj_lseek(int fd, off_t off, int wh);
ssize_t inj_write(int fd, const void *b, size_t n);
long inj_write_all(int fd, const void *b, size_t n);
long inj_pwrite_all(int fd, const void *b, size_t n, s64 off);
long inj_pread_full(int fd, void *b, size_t n, s64 off);
int inj_fsync(int fd);
int inj_ioctl(int fd, int req, ...);
#define open inj_open
#define lseek inj_lseek
#define write inj_write
#define io_write_all inj_write_all
#define io_pwrite_all inj_pwrite_all
#define io_pread_full inj_pread_full
#define fsync inj_fsync
#define ioctl inj_ioctl
