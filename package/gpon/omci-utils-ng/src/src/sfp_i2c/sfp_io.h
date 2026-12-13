/* SPDX-License-Identifier: GPL-2.0-only */
/*@ sfp_io.h — the ONE seam between sfp_i2c and its devices (/dev/sfp_eeprom0|1, /dev/optic0, /dev/onu0, mod_sfp_i2c's
 * /proc/driver/sfp_i2c view) plus the unit's reboot. Two implementations, chosen at link time:
 *   sfp_io_rt.c    THE DROP-IN: raw o32 syscalls (open/close/ioctl/poll); its children (the reboot, config_onu) are spawned,
 *                  never forked (TASKS #673);
 *   sfp_io_fake.c  THE SANDBOX BUILD ONLY (build/mips/sfp_i2c.sbx): routes the same calls into W472's fakedev.c
 *                  device model — the very code the stock ELF runs against in the sandbox — so stock and ours are
 *                  compared on one device model. Never shipped.
 * All return >= 0 or -errno (MIPS numbering). */
#ifndef SFP_IO_H
#define SFP_IO_H

#include "base/base.h"
#include <poll.h>

int sio_open(const char *path);                           /* O_RDWR (stock: open(path, O_RDWR, 0644)) */
int sio_close(int fd);
int sio_ioctl(int fd, u32 req, void *arg);
/*@ reboot the unit (the host's A2[229] = 1 command): sfp_io_rt.c starts `omng reboot_unit --who sfp_i2c --why <why>` DETACHED
 * (the one reboot, omng_reboot.h — TASKS #543: watchdog feeding stopped, clean `reboot`, sysrq-b; stock: kill(1, SIGTERM)
 * alone), as omcid starts it; sfp_io_fake.c = fakedev's kill(1, SIGTERM), so the sandbox still records ONE reboot request for
 * stock and ours alike. 0 = started (an exit != 0 of reboot_unit is logged by sio_reap), < 0 = -errno. */
int sio_reboot(const char *why);
/* hand a HOST write of the A2 identity fields to config_onu as a user change — `fields` is the
 * comma list `config_onu host_identity` takes (sfp_img.h sfp_ident_names). sfp_io_rt.c starts `/usr/sbin/omng config_onu
 * host_identity <fields>` (posix_spawn); wait_ms 0 = DETACHED, in its own session (the daemon never waits: its I2C service goes
 * on; sio_reap collects it), else the
 * daemon waits up to wait_ms for it — the saves before a reboot and at the daemon's stop, where a detached child could be killed
 * before it saved the configuration (its own part is a uci commit and one ubus event; the Save & Apply runs under procd).
 * sfp_io_fake.c appends the request to /var/run/omci-ng/sfp_i2c.handover (the sandbox differential reads it). 0 = started (and,
 * waited for, exited 0). */ /*@ W922 (TASKS #657 D2 step 3) */
int sio_handover(const char *fields, int wait_ms);
/* collect the DETACHED children (sio_reboot, sio_handover with wait_ms 0) that have exited — waitpid by pid, WNOHANG, never a
 * wait: called on every pass of the monitor's loop, so none stays a zombie longer than one pass; an exit != 0 is logged.
 * sfp_io_fake.c starts no process: a no-op. */
void sio_reap(void);
/* poll(2) over fds; the sandbox build maps device fds onto fakedev's select model. timeout_ms -1 = forever. */
int sio_poll(struct pollfd *fds, u32 n, int timeout_ms);
/* write a small text file (sysfs), no shell: 0 or -errno */
int sio_write_file(const char *path, const char *text);
/* read mod_sfp_i2c's /proc/driver/sfp_i2c/stats into buf (NUL-terminated): the length
 * or -errno. sfp_io_rt.c reads the real file; sfp_io_fake.c reads the sandbox's /cfg/w472/state/vpe1_stats (absent unless a
 * scenario writes one: the daemon then publishes `vpe1` null, like a module without the view). */ /*@ DEVIATIONS §B B37; TASKS #546, W652 */
#define SFP_VPE1_STATS_PATH "/proc/driver/sfp_i2c/stats"
long sio_read_vpe1_stats(char *buf, u32 cap);
/* SFP-TC-SHARE: mod_sfp_i2c's /proc/driver/sfp_i2c/chip_a0 — the A0h bytes 0-255 its census read from another device at
 * 0x50 on the router's bus (root only, absent or empty unless read): the length or -errno. sfp_io_fake.c reads the sandbox's
 * /cfg/w472/state/chip_a0. */ /*@ W1291 */
#define SFP_CHIP_A0_PATH "/proc/driver/sfp_i2c/chip_a0"
long sio_read_chip_a0(u8 *buf, u32 cap);
/* The board's own chip written by the driver: ONE write(2) of the 256-byte target image to the same file (sfp_chip.h says what
 * the driver admits). Returns what write(2) returned — 256 = written and read back equal — or -errno. Never retried here: the
 * caller's journal decides what happens next. sfp_io_fake.c: the sandbox's file-backed chip (/cfg/w472/state/chip_a0, the
 * driver's rules, a control file for the next outcome, the stats lines). */ /*@ TASKS #893 b */
long sio_write_chip_a0(const u8 *img, u32 len);
/* 1 = the driver can write the chip (the file's owner may write it: mode 0600), 0 = it cannot (0400: a driver without the
 * write), -errno when the file cannot be looked at. sfp_io_fake.c: /cfg/w472/state/chip_rw present. */
int sio_chip_a0_writable(void);

#endif
