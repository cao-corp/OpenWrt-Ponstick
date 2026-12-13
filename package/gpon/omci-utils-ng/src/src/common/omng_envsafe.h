/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_envsafe.h — is the U-Boot environment this image READ the one U-Boot BOOTS from, at the place /etc/fw_env.config says?
 * The verdict every env writer of omci-utils-ng must get before it writes (2026-10-17, a tester's non-Huawei Falcon stick came
 * back on its old firmware after one boot of ours; omng_env.h omng_uenv_setvars / omng_env_boot_check are the users).
 *
 * WHY. Our image's /etc/fw_env.config is decided by the SIZE of the "uboot_env" partition (uboot-envtools files/lantiq, and
 * omng_envsafe_copies below for a program in preinit): 512 KiB (the MA5671A's, every Huawei / ALU / Nokia Falcon env held in
 * this repo — 29 vendor/community fw_env.config, the spare and live mtd1, an ALU G-010S-P mtd1, all U-Boot
 * 2011.12-lantiq-gpon-1.2.24) = the redundant pair at +0x0 / +0x40000, 0x10000 each; 64 KiB (a T&W board, the Zyxel
 * PMG3000-D20B: W1305 §2.2 step 1, ONE copy, a 4-byte CRC, no flag byte) = one copy at +0x0, read and written like the pair
 * (the board's own firmware writes it too). A stick we have never seen may still differ. Three ways a write of ours can then
 * change what U-Boot boots or destroy what it holds, none of which uenv's own checks catch except the first:
 *   UNREADABLE  no copy has a valid CRC at the configured offset/size. uenv already refuses (difference 2), but uboot-envtools'
 *               fw_setenv (goi_store_uboot.sh, platform.sh, the monitor's spawn) substitutes its built-in default env and
 *               WRITES it (fw_env.c fw_env_open "Bad CRC, using default environment" -> dirty -> fw_env_flush).
 *   DISAGREE    both copies valid, their data differ, and U-Boot 2011.12's rule (copy 0 ONLY for flags (1,0), every other
 *               pair -> copy 1: uenv_select_uboot) names the other copy than fw_env's / uenv's rule (equal flags -> copy
 *               0, ...). A write then copies the env U-Boot does NOT boot over the one it does — e.g. an older
 *               committed_image. Canonical flags (1,0)/(0,1), the only state U-Boot's saveenv, fw_env.c and uenv leave,
 *               never disagree.
 *   GEOMETRY    the env U-Boot stored describes itself — this U-Boot family sets env_offs / env_offs_redund (absolute flash
 *               offsets of copy 0 / copy 1: 0x40000 / 0x80000 on the spare, the live unit and the ALU dump) — and that
 *               description does not match the configured copies (a CRC-valid copy 0 with a misplaced copy 1: our write
 *               would erase 64 KiB that is not the env, and the obsolete-flag byte would flip U-Boot to its real copy 1).
 * NOT DETECTED (documented limits): an env without env_offs whose copy 1 sits elsewhere while copy 0 matches; a stale but valid
 * foreign env at our offsets while the real one is elsewhere; anything a U-Boot decides outside its env.
 *
 * PURE (crc32_ieee, uenv_get, uenv_select_uboot, parse_u64_full, snprintf — all in PURE_SRC): host tests include it
 * as is. */
#ifndef OMNG_ENVSAFE_H
#define OMNG_ENVSAFE_H

#include "base/base.h"
#include "parse/parse.h"
#include "crc32/crc32.h"
#include "uenv/uenv.h"
#include <string.h>
#include <stdio.h>

enum omng_envsafe { OMNG_ENVSAFE_OK = 0, OMNG_ENVSAFE_UNREADABLE = 1, OMNG_ENVSAFE_DISAGREE = 2, OMNG_ENVSAFE_GEOMETRY = 3 };

static inline const char *omng_envsafe_name(int v)
{
	return v == OMNG_ENVSAFE_OK ? "ok" : v == OMNG_ENVSAFE_UNREADABLE ? "unreadable" : v == OMNG_ENVSAFE_DISAGREE ? "disagree"
	     : v == OMNG_ENVSAFE_GEOMETRY ? "geometry" : "?";
}

/*@ How many 64 KiB env copies a "uboot_env" partition of `size` bytes holds, by its SIZE alone (never a board name): 2 = the
 * redundant pair at +0x0 / +0x40000 (it needs 0x50000: the MA5671A's 512 KiB), 1 = one copy at +0x0 (a 64 KiB partition: the
 * T&W board), 0 = none fits. THE rule of uboot-envtools files/lantiq (the shell copy, for /etc/fw_env.config at first boot) —
 * gate 2kq (port_scoping/scripts/fwenv_safety_check.py) runs the shell copy, envsafe_test.py this one, over ONE vector list
 * (env_copies_vectors.json). */
#define OMNG_ENVSAFE_COPY_SIZE 0x10000u
#define OMNG_ENVSAFE_COPY1_OFF 0x40000u
static inline u32 omng_envsafe_copies(u64 size)
{
	return size >= OMNG_ENVSAFE_COPY1_OFF + OMNG_ENVSAFE_COPY_SIZE ? 2 : size >= OMNG_ENVSAFE_COPY_SIZE ? 1 : 0;
}

/* the absolute flash offset of one configured copy (partition offset + config offset); known = false when it cannot be
 * established (a regular file, a kernel without /sys/class/mtd/mtdN/offset) */
struct omng_envsafe_geo { bool known; u64 abs; };

/* "/dev/mtd<N>" -> N (the character device, never mtdblock / "mtd1ro"); false otherwise */
static inline bool omng_envsafe_mtd_index(const char *path, u32 *idx)
{
	static const char pfx[] = "/dev/mtd";
	for (u32 i = 0; i < sizeof pfx - 1; i++)
		if (path[i] != pfx[i]) return false;
	return parse_u32_full(path + sizeof pfx - 1, 10, idx) == 0 && path[sizeof pfx - 1] >= '0' && path[sizeof pfx - 1] <= '9';
}

/* U-Boot's own value (hex, "0x" optional — U-Boot's numeric convention); false if absent or not a number */
static inline bool omng_envsafe_hexvar(const u8 *data, u32 dlen, const char *name, u64 *v, bool *present)
{
	const char *s = uenv_get(data, dlen, name);
	*present = s != NULL;
	return s && parse_u64_full(s, 16, v) == 0;
}

/* The verdict on the env as uenv_open read it: img0 / img1 the two configured copies (img1 NULL = a single-copy config),
 * envsize their size, fw_sel the copy uenv (= fw_env.c) selected (<0: none valid), nor = the copies are a BOOLEAN-flag
 * pair (NOR: uenv's scheme), the only case U-Boot 2011.12's rule applies to (uenv's readers_select does the same),
 * geo[] each copy's absolute offset.
 * Returns OMNG_ENVSAFE_*; why (cap > 0) gets one sentence for the log (never a variable's VALUE other than env_offs*). */
static inline int omng_envsafe_check(const u8 *img0, const u8 *img1, u32 envsize, int fw_sel, bool nor,
				     const struct omng_envsafe_geo geo[2], char *why, u32 cap)
{
	bool red = img1 != NULL;
	u32 hdr = red ? 5 : 4;
	if (why && cap) why[0] = 0;
	if (envsize <= hdr + 1 || fw_sel < 0 || fw_sel > (red ? 1 : 0)) {
		if (why) snprintf(why, cap, "no copy of the U-Boot environment has a valid CRC at the configured place and size");
		return OMNG_ENVSAFE_UNREADABLE;
	}
	if (red && nor) {
		int ub = uenv_select_uboot(img0, img1, envsize);
		bool ok0 = crc32_ieee(0, img0 + 5, envsize - 5) == uenv_crc_stored(img0);
		bool ok1 = crc32_ieee(0, img1 + 5, envsize - 5) == uenv_crc_stored(img1);
		if (ok0 && ok1 && ub >= 0 && ub != fw_sel && memcmp(img0 + 5, img1 + 5, envsize - 5) != 0) {
			if (why) snprintf(why, cap, "both copies are valid with flags (%u,%u) and different contents: U-Boot boots copy %d, "
					     "fw_setenv would edit copy %d", img0[4], img1[4], ub, fw_sel);
			return OMNG_ENVSAFE_DISAGREE;
		}
	}
	const u8 *data = (fw_sel ? img1 : img0) + hdr;
	u32 dlen = envsize - hdr;
	u64 o0 = 0, o1 = 0;
	bool p0, p1;
	bool n0 = omng_envsafe_hexvar(data, dlen, "env_offs", &o0, &p0);
	bool n1 = omng_envsafe_hexvar(data, dlen, "env_offs_redund", &o1, &p1);
	if ((p0 && !n0) || (p1 && !n1)) {
		if (why) snprintf(why, cap, "U-Boot's env_offs/env_offs_redund is not a number");
		return OMNG_ENVSAFE_GEOMETRY;
	}
	if (p1 && !red) {
		if (why) snprintf(why, cap, "U-Boot keeps two copies (env_offs_redund=0x%llx) but /etc/fw_env.config names one",
				     (unsigned long long)o1);
		return OMNG_ENVSAFE_GEOMETRY;
	}
	if (red && p0 && !p1) {
		if (why) snprintf(why, cap, "U-Boot names one copy (env_offs=0x%llx) but /etc/fw_env.config names two",
				     (unsigned long long)o0);
		return OMNG_ENVSAFE_GEOMETRY;
	}
	if (p0 && geo && geo[0].known && geo[0].abs != o0) {
		if (why) snprintf(why, cap, "U-Boot's env_offs=0x%llx but /etc/fw_env.config's first copy is at flash 0x%llx",
				     (unsigned long long)o0, (unsigned long long)geo[0].abs);
		return OMNG_ENVSAFE_GEOMETRY;
	}
	if (p1 && red && geo && geo[1].known && geo[1].abs != o1) {
		if (why) snprintf(why, cap, "U-Boot's env_offs_redund=0x%llx but /etc/fw_env.config's second copy is at flash 0x%llx",
				     (unsigned long long)o1, (unsigned long long)geo[1].abs);
		return OMNG_ENVSAFE_GEOMETRY;
	}
	return OMNG_ENVSAFE_OK;
}

#endif
