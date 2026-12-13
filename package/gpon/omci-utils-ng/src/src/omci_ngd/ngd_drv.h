/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ngd_drv.h — omci_ngd's own handles on /dev/onu0 and /dev/optic0: open, enable the event FIFO, read it
 * (task #452 step 2d, W486). MIPS only (syscalls). The decode is ngd_ev.c.
 *
 * Why a second handle is safe for omcid (DATA, both drivers; IMPL_STATUS_HUB.md §9.1): every open() gets its own
 * struct onu_device / optic_device with its OWN event FIFO and its own ioctl semaphore; FIO_ONU_EVENT_ENABLE_SET and
 * FIO_OPTIC_EVENT_SET change only the calling handle's FIFO; the driver's worker thread copies each event into
 * every handle that enabled it, and a full FIFO on one handle only loses that handle's copy.
 *
 * Drop-in build: the real devices, by ioctl (the 7.5.1 ABI: ONU event magic 2 nr 200/201/202, optic event magic 220
 * nr 0/1/2). NGD_SANDBOX build (tests only): "./dev/onu0" and "./dev/optic0" are SOCK_SEQPACKET sockets served by the
 * test's fake driver (sandbox/events_sbx.py); the protocol is in ngd_drv.c. */
#ifndef NGD_DRV_H
#define NGD_DRV_H

#include "base/base.h"

enum { NGD_DEV_ONU = 0, NGD_DEV_OPTIC = 1 };

#define NGD_ONU_READ_BUF   8192u   /*@ >= the largest ONU FIFO our mask can select (4 KiB): the driver copies a
                                      whole element whatever the exchange length says (drv_onu_linux.c FIFO arm;
                                      oracle @0x4c570-0x4c59c: __copy_user of the peeked length) */
#define NGD_OPTIC_READ_BUF 1024u   /*@ >= the optic per-handle FIFO (512 B); same copy rule (oracle @0x1b7d0) */

/* fd, or -errno (a missing device is -ENOENT). */
int ngd_drv_open(int dev);
/* ONU: FIO_ONU_EVENT_ENABLE_SET(mask); optic: FIO_OPTIC_EVENT_SET(mask ? OPTIC_ENABLE : OPTIC_DISABLE).
 * 0, the driver's error code, or -errno. */
int ngd_drv_enable(int dev, int fd, u32 mask);
/* Read back what the driver holds for THIS handle (ONU mask / optic 0|1). 0 or an error. */
int ngd_drv_mask(int dev, int fd, u32 *mask);
/* One element into buf (cap >= NGD_*_READ_BUF): its length (>= 8), 0 = FIFO empty, < 0 = -errno.
 * *overflow = the ONU driver's per-handle overflow flag (exchange error == 1); the optic driver has none (false). */
long ngd_drv_read(int dev, int fd, u8 *buf, u32 cap, bool *overflow);
/* The stall guardian's call (omci_ngd.c): stop the driver cloning events into this handle — ONU mask 0 (the driver
 * deletes the handle's FIFO: onu_event_enable_set, mask 0 = teardown only), optic OPTIC_DISABLE. Waits for no reply
 * in the sandbox build (two processes share the handle there). 0 or an error. */
int ngd_drv_suspend(int dev, int fd);
/* FIO_PLOAM_STATE_GET on the ONU handle: {curr_state, previous_state, elapsed_msec}. 0 or an error. */
int ngd_drv_ploam_state(int fd, u32 st[3]);
/*@ One driver CLI command on this handle (the live sampler's `cli` source, TASKS #498): gpon_cli on the ONU or optic
 * CLI ioctl; reply >= GPON_CLI_BUF bytes. The reply length, or < 0. ⚠ The caller builds the command with
 * ngd_live_cli_cmd (never a reset mask other than 0). */
long ngd_drv_cli(int dev, int fd, const char *cmd, char *reply, u32 cap);
/*@ The live sampler's OWN handle (TASKS #498 phase 1b): /dev/onu0 or /dev/optic0 opened like ngd_drv_open, never given an
 * event mask (the drivers then keep no FIFO for it). Sandbox build: "./dev/onu0.live" / "./dev/optic0.live" (the live
 * sandbox's fake, sandbox/live_sbx.py). fd or -errno. */
int ngd_drv_open_live(int dev);
/* A typed getter (the 7.5.1 ioctl id, its out size): 0 = answered, 1 = the driver returned an error code, < 0 = -errno of
 * the transport (the caller reopens the handle). Sandbox: an "IOCT" record answered by the fake. */
int ngd_drv_typed(int fd, u32 req, void *buf, u32 len);
void ngd_drv_close(int fd);

#endif
