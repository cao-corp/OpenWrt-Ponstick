/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_dev.h — the driver calls, byte-for-byte as stock issues them (SYS).
 *
 * /dev/sfp_eeprom0|1 (mod_sfp_i2c, magic 'S'): every call passes a 12-byte control block {u32 rc; u32 len; void
 * *pdata}, rc = 0, len = the buffer size stock passes (644 for the data verbs, 4 masked_set, 1 addr/processing,
 * 0 current_set); data verbs use a 648-byte {be16 count; be16 start; u8 data[640]} buffer (stock's stack buffer,
 * zeroed then filled). Result = ioctl() != 0 ? (stderr "ERROR: ioctl.err = %i, ex.error = %i\n", -1) : ctrl.rc;
 * an fd that cannot be opened is returned as the (negative) result, silently — fn_402e4c/fn_402e10.
 * /dev/optic0, /dev/onu0: Lantiq fio_exchange {s32 error; u32 length; void *p_data}; a READ-only command zeroes the
 * buffer first; result = min(ioctl() < 0 ? -1 : 0, error) — fn_402058/fn_4020b8. */
#ifndef SFP_DEV_H
#define SFP_DEV_H

#include "base/base.h"

#define SFP_NR_SET 0x82845300u
#define SFP_NR_GET 0xc2845301u
#define SFP_NR_ADDR_SET 0x80015302u
#define SFP_NR_ADDR_GET 0x40015303u
#define SFP_NR_WR_GET 0xc2845306u
#define SFP_NR_RD_GET 0xc2845307u      /*@ W652: ours only — stock2's daemon never issues it (SPEC_SFP_I2C §2.2) */
#define SFP_NR_CURRENT_SET 0x20005308u
#define SFP_NR_MASKED_SET 0x8004530bu
#define SFP_NR_PROCESSING 0x8001530cu
/*@ TASKS #624 (SFP-WP): the oracle's write-protect verbs (stock2's tool has wrappers for 4/5/9 that nothing calls, SPEC §1.2;
 * nr 10 is in no stock userland at all, W37 §7.3). wp[] is one byte per I2C address 0..255 of the minor, a SET bit keeps the
 * host's hands off that data bit; our EEPROM engine enforces it (inner engine/sfp_i2c_tc.c wp_keep, SFP-TC-WP) */
#define SFP_NR_WP_RANGE_SET 0x80045304u
#define SFP_NR_WP_RANGE_CLEAR 0x80045305u
#define SFP_NR_WP_MASK_SET 0x82845309u
#define SFP_NR_WP_MASK_GET 0xc284530au

int dev_sfp_fd(int minor);                                   /* lazy open, cached; < 0 on failure */
int dev_set(int minor, const u8 *data, u32 len, u32 start);
int dev_get(int minor, u8 *out, u32 len, u32 start);
int dev_set8(int minor, u32 off, u8 v);                      /* fn_403668 */
int dev_get8(int minor, u32 off, u8 *v);                     /* fn_4036b0 */
int dev_set16(int minor, u32 off, u16 v);                    /* fn_4036c8 (big-endian) */
int dev_get16(int minor, u32 off, u16 *v);                   /* fn_40372c */
int dev_get32(int minor, u32 off, u32 *v);                   /* fn_4037e4 */
int dev_masked8(int minor, u32 off, u8 v, u8 mask);          /* fn_40367c -> fn_402e94 (nr 11) */
int dev_addr_set(int minor, u8 addr);
int dev_addr_get(int minor, u8 *addr);
int dev_current_set(int minor);
int dev_processing(int on);                                  /* nr 12 on minor 0 */
int dev_wr_get(int minor, u8 flags[256]);                    /* nr 6, clear-on-read */
int dev_rd_get(int minor, u8 flags[256]);                    /* nr 7, clear-on-read */ /*@ TASKS #546, W652 */
int dev_wp_range(int minor, bool set, u32 start, u32 count); /* nr 4 (set: 0xFF) / nr 5 (clear: 0x00), {be16 count, be16 start} */ /*@ #624 */
int dev_wp_mask_set(int minor, const u8 *mask, u32 count, u32 start);  /* nr 9, wp[start..] = mask[] */ /*@ #624 */
int dev_wp_get(int minor, u8 wp[256]);                       /* nr 10, the whole wp[]; SILENT on failure (like rd_get) */ /*@ #624 */
void dev_close_all(void);                                    /* fn_403adc */

int dev_fio(int fd, u32 cmd, void *buf, u32 len);

#endif
