/* SPDX-License-Identifier: GPL-2.0-only */
/*@ co_inflate.h — bounded RFC 1951 inflate + RFC 1952 gunzip (PURE: no syscalls, no heap, host-testable).
 *
 * Written for `config_onu update` (DECISIONS.md D3: "parse the new goi_config value completely"): the goi_config
 * U-Boot variable is `uuencode -m` of a tar.gz (goi_store_uboot.sh), so a complete parse needs a gunzip.
 * Design: a canonical-Huffman decoder in the style of Mark Adler's puff.c (decode bit by bit from per-length
 * counts; slower than table decoding, trivially bounded and small — the payload is ~1 KiB compressed).
 * Every error is a return value; nothing reads past `inlen` or writes past `outcap`.
 */
#ifndef CO_INFLATE_H
#define CO_INFLATE_H

#include "base/base.h"

#define CO_INF_EINPUT   (-1)   /* ran out of input */
#define CO_INF_EOUTPUT  (-2)   /* output would exceed outcap */
#define CO_INF_EBLOCK   (-3)   /* invalid block type (3) */
#define CO_INF_ESTORED  (-4)   /* stored block length / complement mismatch */
#define CO_INF_ECODE    (-5)   /* invalid Huffman code set or symbol */
#define CO_INF_EDIST    (-6)   /* distance reaches before the start of the output */
#define CO_INF_EGZHDR   (-7)   /* not a gzip member (magic, method 8, reserved flags) */
#define CO_INF_EGZCRC   (-8)   /* CRC32 or ISIZE trailer mismatch (or FHCRC mismatch) */
#define CO_INF_ETRAIL   (-9)   /* bytes after the gzip member */

/* Raw deflate stream. Returns the number of bytes written (>= 0) or a CO_INF_E* code. *consumed (may be NULL)
 * receives the number of input bytes used, rounded up to the byte holding the last bit. */
long co_inflate(const u8 *in, u32 inlen, u32 *consumed, u8 *out, u32 outcap);

/* One complete gzip member occupying EXACTLY inlen bytes (trailing bytes are refused: this is a strict parser).
 * FEXTRA/FNAME/FCOMMENT/FHCRC are honoured. The CRC32 and ISIZE trailer are verified. */
long co_gunzip(const u8 *in, u32 inlen, u8 *out, u32 outcap);

const char *co_inflate_strerror(long code);

#endif
