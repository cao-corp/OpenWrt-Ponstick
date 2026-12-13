/* SPDX-License-Identifier: GPL-2.0-only */
/*@ co_goi.h — complete parser and update validator for the goi_config U-Boot variable (PURE, host-tested).
 *
 * FORMAT (DATA, 2026-09-25): goi_store_uboot.sh (stock2 /opt/lantiq/bin) builds the value as
 *     tar cz -C / <files of /etc/goiupgrade.conf> | uuencode -m goi_config | tr '\n' '@'
 * and recover_goi.sh reverses it (tr '@' '\n' | uudecode | tar zxf - -C /). Measured on the two units' env dumps
 * (device_backup/, read-only; values never copied): 1225 / 1229 characters, "begin-base64 644 goi_config@", 60-char
 * base64 lines, "@====@" at the end; a gzip member (FLG 0) of a GNU-magic ("ustar  \0") tar with exactly the five
 * /etc/goiupgrade.conf files: etc/optic/goi_table_laser_ref_base.csv, goi_table_laser_ref.csv, goi_table_vapd_bd.csv,
 * goi_age (one digit) and etc/config/goi_config (a UCI file, 11 named `goi` sections, 36 options: numbers plus the
 * text option CalibrationTimestamp). The two units differ in WHICH section holds P0_0/P1_0 — keys are per unit.
 *
 * DECISIONS.md D3 (user, 2026-09-25), implemented here: parse the new value completely; refuse if any key present
 * in the current value is missing, if the size is outside the known range, or if a value fails to parse. "Keys":
 * the tar members, the UCI section.option names of every member under etc/config/, and each CSV table's `Type=` line.
 * "Fails to parse": the envelope, base64, gzip (CRC + ISIZE), tar (header checksums, end marker), a UCI file
 * (STRICT, as the uci CLI), a CSV data cell that is not a number, goi_age that is not an integer, and an option
 * that is numeric in the current value but not in the new one. NO judgement of calibration numbers.
 * Extra safety (the tar is extracted to / at boot by recover_goi.sh as root): members must be regular files whose
 * names appear in /etc/goiupgrade.conf (absolute paths, "..", links, devices are refused). The name checked is the
 * one stock2's busybox tar extracts to: the header's prefix field is applied for GNU and POSIX magic alike (W489
 * F-03). Mode and owner are not checked: busybox applies the header's, and both units' own archives are uid/gid 0
 * with modes 0644 (the three CSVs) and 0755 (goi_age, goi_config) (DATA, device_backup dumps, W495) — a mode rule
 * would be a judgement D3 does not make.
 */
#ifndef CO_GOI_H
#define CO_GOI_H

#include "base/base.h"
#include "str/str.h"
#include "arena/arena.h"
#include "ucf/ucf.h"

#define CO_GOI_PREFIX "begin-base64 644 goi_config@"
#define CO_GOI_SUFFIX "@====@"
/* the known size range of the VALUE (characters): 1000 = our LuCI validator's floor (config_goi.js vGoi), and
 * both measured units are ~1225; 8191 = the largest value stock config_onu could ever read (8192-byte buffer). */
#define CO_GOI_VALUE_MIN 1000u
#define CO_GOI_VALUE_MAX 8191u
#define CO_GOI_GZ_MAX 6144u              /* 8191 base64 characters decode to < 6144 bytes */
#define CO_GOI_TAR_MAX (64u * 1024)
#define CO_GOI_MEMBER_MAX (16u * 1024)
#define CO_GOI_MAX_MEMBERS 16u
#define CO_GOI_REQUIRED "etc/config/goi_config"

struct co_goi_member {
	char name[160];
	const u8 *data;
	u32 size;
};
struct co_goi {
	u8 gz[CO_GOI_GZ_MAX];
	u32 gzlen;
	u8 tar[CO_GOI_TAR_MAX];
	u32 tarlen;
	struct co_goi_member m[CO_GOI_MAX_MEMBERS];
	u32 n;
};

/* The member allowlist: the non-comment lines of /etc/goiupgrade.conf (text may be NULL -> the built-in list,
 * which equals stock2's file). Returns the number of entries stored in names[] (pointers into `buf`). */
u32 co_goi_allowlist(const char *text, size_t len, char *buf, size_t bufcap, const char **names, u32 max);

/* Parse `value` completely (envelope, base64, gunzip, tar, member contents). 0 = OK; < 0 = refused, with the
 * reason in *why. allow == NULL accepts any SAFE member name (used for the CURRENT value, whose keys are only
 * read, never extracted by us). `scratch` holds the UCI models while checking (>= 32 KiB recommended). */
int co_goi_parse(struct co_goi *g, const char *value, const char *const *allow, u32 nallow, struct arena *scratch,
		 strbuf *why);

/*@ The archive alone (TASKS #539, omng goi_decode): envelope, base64, gunzip, tar with safe member names and the
 * required etc/config/goi_config — no size range, no allowlist, no content rule. 0 = OK, < 0 = refused (*why). */
int co_goi_unpack(struct co_goi *g, const char *value, strbuf *why);

/* Every key of `cur` must be present in `neu` (see the header comment). 0 = OK, < 0 = refused (*why). */
int co_goi_compare(const struct co_goi *cur, const struct co_goi *neu, struct arena *scratch, strbuf *why);

const struct co_goi_member *co_goi_find(const struct co_goi *g, const char *name);

/* The tar walker of every calibration archive here (the goi_config value's and the record block's, co_goirec.h): header
 * checksums, GNU / POSIX magic, member names as busybox tar forms them (refused when unsafe), regular files only, sizes <=
 * member_max, no member twice, the end-of-archive marker and only zeros after it; allow (NULL = any safe name) lists the
 * names a member may have. With CO_TAR_SKIP_DIRS a directory entry (type '5', size 0) is passed over and not counted: the
 * record's archive carries its directories; the goi_config value's never has one and refuses it. The members
 * (data pointing into tar) go to mm[0..*n), at most max. 0 = OK, < 0 = refused (*why). */ /*@ W1305 §2.3 */
#define CO_TAR_SKIP_DIRS 1u
int co_tar_walk(const u8 *tar, u32 tarlen, struct co_goi_member *mm, u32 max, u32 *n, u32 member_max, u32 flags,
		const char *const *allow, u32 nallow, strbuf *why);
/* [+-]? ( 0x<hex>+ | <dec>+[.<dec>*] | .<dec>+ ) ([eE][+-]?<dec>+)? — the whole string. */
bool co_is_number(const char *s, size_t n);

#endif
