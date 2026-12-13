/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ui.h — `omng uboot_inspect`: what U-Boot is on the unit (TASKS #531 item 16, W636; notes and the document:
 * port_scoping/omci_utils/IMPL_UBOOT_INSPECT.md, STATUS_SCHEMA.md §14).
 *
 * The caller reads the WHOLE U-Boot partition (on the unit /dev/mtd0, opened O_RDONLY — never a write) into one buffer;
 * this core reports from those bytes only: the partition size and the bytes actually used (everything before the
 * trailing 0xFF run), md5 + sha256 of the used bytes and of the whole partition, the version banner(s)
 * ("U-Boot <release> (<Mon DD YYYY> - <HH:MM:SS>)<ident>"), the toolchain strings, the board / build / prompt strings, and
 * the COMPILED-IN default environment (U-Boot's NUL-separated name=value block ending in an empty string) — every copy
 * found, the first one in full. Nothing is guessed: what is not found is null, and an error CODE says why.
 *
 * PURE tier (no system call): the host tests build it with ASan/UBSan. No allocation: results point into the caller's
 * buffer; the tables below are part of struct ui.
 */
#ifndef UI_H
#define UI_H

#include "base/base.h"
#include "str/str.h"
#include "sha256/sha256.h"
#include <time.h>

#define UI_TOOL    "uboot_inspect"
#define UI_VERSION "omci-utils-ng uboot_inspect 1.0"

#define UI_DEV_CAP     (1u << 20)      /* the partition is read whole; a bigger device is refused (device_too_big) */
#define UI_JSON_CAP    (256u << 10)    /* the rendered document */
#define UI_MAX_ERRS    12u
#define UI_MAX_BANNERS 4u
#define UI_MAX_BLOCKS  4u              /* default-environment copies */
#define UI_MAX_ENTRIES 512u            /* entries per copy (more: env_truncated, the copy is cut) */
#define UI_ENV_MIN     4u              /* a NUL-separated run of fewer name=value strings is not reported as an env */
#define UI_NAME_MAX    64u             /* an env name longer than this is not a name */
#define UI_VALUE_MAX   4096u           /* an env value longer than this is not a value (U-Boot's console buffer scale) */
#define UI_STR_MAX     200u            /* a banner / toolchain / board string longer than this is not one */

struct ui_str {                        /* a run of buf; len 0 + off 0 = absent */
	u32 off, len;
};

struct ui_banner {
	struct ui_str text;                /* the whole string */
	struct ui_str release, date, time, ident;   /* parsed parts; release.len == 0 = the string did not parse */
};

struct ui_entry {
	u32 off;                           /* the name starts here; the value at off + nlen + 1 */
	u32 nlen, vlen;
};

struct ui_block {
	u32 off, bytes;                    /* first entry .. the empty terminator, inclusive */
	u32 count;                         /* entries reported (<= UI_MAX_ENTRIES) */
	bool trimmed;                      /* the first entry's string began with bytes that are not a name (they were skipped) */
	bool cut;                          /* more than UI_MAX_ENTRIES entries */
	struct ui_entry e[UI_MAX_ENTRIES];
};

struct ui_digest {
	u8 md5[16];
	u8 sha256[32];
};

struct ui {
	const u8 *buf;
	u32 len;                           /* bytes read (== dev_bytes unless an error cut the read) */
	u64 dev_bytes;                     /* the device's size */
	u32 used;                          /* buf[0..used) holds every byte that is not 0xFF at the end */
	bool hashed;
	struct ui_digest d_used, d_whole;
	struct ui_banner banners[UI_MAX_BANNERS];
	u32 nbanners;
	struct ui_str compiler, linker, board, build, prompt;
	struct ui_block blocks[UI_MAX_BLOCKS];
	u32 nblocks;
	const char *err[UI_MAX_ERRS];
	u32 nerr;
};

void ui_init(struct ui *u, const u8 *buf, u32 len, u64 dev_bytes);
/* record an error code once (static strings; beyond UI_MAX_ERRS the last slot reads "errors_truncated") */
void ui_error(struct ui *u, const char *code);
/* analyse buf[0..len): sizes, digests, strings, default environment */
void ui_inspect(struct ui *u);

struct ui_cost {
	const char *dev;
	u32 cost_ms, cpu_ms;
	s32 rss_peak_kb;                   /* -1 = unknown */
	s32 pid;
	u32 uptime_s, updated_s;
};
void ui_render(const struct ui *u, const struct ui_cost *c, strbuf *sb);

/* ---- digests (ui_hash.c, PURE) ---- */
struct ui_md5 {
	u32 h[4];
	u64 n;
	u8 blk[64];
};
void ui_md5_init(struct ui_md5 *c);
void ui_md5_update(struct ui_md5 *c, const u8 *p, u32 n);
void ui_md5_final(struct ui_md5 *c, u8 out[16]);

struct ui_sha256 {                     /*@ rt's SHA-256 (rt/sha256.c, TASKS #572: moved there from ui_hash.c) */
	struct sha256 s;
};
void ui_sha256_init(struct ui_sha256 *c);
void ui_sha256_update(struct ui_sha256 *c, const u8 *p, u32 n);
void ui_sha256_final(struct ui_sha256 *c, u8 out[32]);

#endif
