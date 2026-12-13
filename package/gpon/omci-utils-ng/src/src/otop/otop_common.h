/* SPDX-License-Identifier: GPL-2.0-only */
/*@ otop_common.h — shared helpers for the FORMATTED otop groups (TASKS #589, W761 §12.5). The status (1) group
 * (otop_status.c, 2026-10-12) established these as byte-exact re-derivations of the vendor otop's optic helpers; the
 * remaining formatted groups (configuration / range / monitor / fusing / alarms) reuse them through this module so
 * there is ONE definition (the group .c files are all linked into the one otop applet). otop_status.c keeps its own
 * file-static copies (separate TU, no clash) and is left untouched.
 *
 * DATA (otop, MIPS16e): the big-endian accessors mirror the MIPS lh/lhu/lbu loads; otop_fxp is optic's fixed-point
 * formatter @0x401320 (wrapper @0x401378), proven instruction-by-instruction identical to otop_status.c's fxp
 * (W761 §12.5): *ip = |v|>>shift; *fp = round((|v| & ((1<<shift)-1) & 0xffff)*scale)>>shift with a carry when
 * *fp==scale; *sp (optional) = (v<0). The line printer (libtop @0x400ee0 / @0x400d00) formats with the vendor format
 * string and appends '\n' — otop_emit is snprintf-by-the-caller + the '\n', exactly as otop_status.c's emit. */
#ifndef OMNG_OTOP_COMMON_H
#define OMNG_OTOP_COMMON_H

#include "base/base.h"
#include "top.h"

/* one fetch ioctl: request id, destination offset in the result buffer, size (bytes). All the formatted groups ported
 * so far issue only _IOR reads (no _IOWR input packing); status (1) handles its two _IOWR packings inline instead. */
struct otop_ioc { u32 req; u32 off; u32 size; };

/* issue the group's fetch ioctls in stream order into b[] (each `size` bytes at `off`). Caller zeroes b[] first. */
void otop_fetch(const struct top_ctx *c, unsigned char *b, const struct otop_ioc *d, unsigned n);

/*@ a signed 16-bit big-endian field (lib/base get_be16 / get_be32 read the unsigned ones — W908: until then this file
 * exported its own otop_be16 / otop_be32) */
int otop_s16v(const unsigned char *b, u32 o);

/*@ optic's fixed-point formatter (@0x401320): ip,fp = integer/hundredths of |v|>>shift; sp (if non-NULL) = (v<0) */
void otop_fxp(int v, int shift, int scale, int *ip, int *fp, int *sp);

/* write one body line (text + a trailing '\n'), built with musl snprintf by the caller */
void otop_emit(int outfd, const char *s);

#endif
