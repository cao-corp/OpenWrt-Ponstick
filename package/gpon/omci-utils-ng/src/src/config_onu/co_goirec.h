/* SPDX-License-Identifier: GPL-2.0-only */
/*@ co_goirec.h — the unit's laser calibration from a CALIBRATION RECORD BLOCK (PURE: no syscalls, no heap, host-tested;
 * W1434 ZA, port_scoping/a4_specs/W1434_parts/ZA.md).
 *
 * WHICH BOARDS: those whose sticks.json row names a record (src/common/omng_board.h cal_*; today T&W's board of the Zyxel
 * PMG3000-D20B, partition SECTION_EGIS). Every other board keeps its calibration in the U-Boot env's goi_config (co_goi.h),
 * and nothing here runs on it. No board name is read here: the caller passes the row's format.
 *
 * THE FORMAT (DATA: W1305 §2.2 step 2 and §2.3 — the boot loader's egis_init and the vendor's own start, egistool -e, read it
 * so; three whole-flash dumps of two units, modelled by port_scoping/scripts/pmg3000_sim.py egis_block / egis_file):
 *   +0           big-endian CRC32 (IEEE) of bytes 4 .. size-1 — the whole record
 *   +store       big-endian CRC32 of the file, then its big-endian length
 *   +file        the file: ONE gzip member holding a tar (GNU magic, with its directory entries) whose members sit under
 *                <dir>/: <dir>/config/goi_config (Lantiq's OLD-layout calibration: a `uci export` file on calibrated
 *                units, the commented template on others), <dir>/optic/goi_table_laser_ref.csv, goi_table_laser_ref_base.csv,
 *                goi_age, sometimes goi_table_vapd_bd.csv, and files the bring-up does not use (rssi_parameter, the
 *                correction tables, a script).
 * THE RESULT: the five files the env path (config_onu boot step R, recover_goi.sh's `tar zxf -C /`) writes —
 * etc/optic/goi_table_laser_ref_base.csv, goi_table_laser_ref.csv, goi_table_vapd_bd.csv, goi_age, etc/config/goi_config —
 * in that order (pmg3000_sim.GOI_MEMBERS), as port_scoping/scripts/pmg3000_sim.py goi_files makes them:
 *   · the three tables / goi_age byte for byte;
 *   · goi_config in the ONE form `uci export` writes (co_goirec_normal: comments and blank lines dropped, VALUES UNTOUCHED, a
 *     line of any other kind REFUSES — never a guess);
 *   · goi_table_vapd_bd.csv: the archive's own, else the one row V2.50's own start builds (load_egis_file.sh, W1305 §2.3):
 *     "<temperature_tables Tref>; <VAPD_bd_ref>", from the first option of each name.
 * NOTHING is extracted — and *why says so in plain words — when: the record's CRC does not match (damaged, or erased); the
 * store holds no file (length 0, all-ones, or past the block — what the boot loader leaves after rewriting an erased block
 * with its defaults, W1305 §2.2 step 2); the file's own CRC does not match; the gzip or the tar does not unpack; a member
 * the result needs is missing; goi_config holds a line of an unknown kind or no option; a result file exceeds what the
 * calibration readers take (16 KiB, optic_cal.c / goi_decode); the APD table is absent and Tref / VAPD_bd_ref are too.
 * A record whose parameters the boot loader re-initialised keeps the rest of its block (egis_init rewrites bytes 0..1023 and
 * recomputes the CRC — W1305 §2.2 step 2, pmg3000_sim.egis_reinit): its archive, when its OWN CRC matches, is the unit's
 * file, byte for byte, and is taken — the vendor firmware takes it too (load_egis_file.sh reads the store whatever the
 * parameters say).
 * Where ours and the simulator's reference part (declared, each a REFUSAL here where the reference converts): a name with a
 * non-ASCII letter (the reference's \w is Unicode), a NUL byte, a goi_config without any option, missing Tref / VAPD_bd_ref
 * (the reference writes the row "; "), a file over 16 KiB, a gzip member followed by more bytes. */
#ifndef CO_GOIREC_H
#define CO_GOIREC_H

#include "base/base.h"
#include "str/str.h"
#include "co_goi.h"

#define CO_GOIREC_REC_MAX  (256u * 1024)     /* the largest record block a board row may name (sticks_check.py) */
#define CO_GOIREC_TAR_MAX  (256u * 1024)     /* the unpacked tar (the two units' archives: 44 and 56 KiB) */
#define CO_GOIREC_FILE_MAX 16383u            /* one result file: what optic_cal.c / goi_decode read (16 KiB with the NUL) */
#define CO_GOIREC_MEMBERS  32u
#define CO_GOIREC_NFILES   5u
#define CO_GOIREC_VAPD_MAX 256u

struct co_goirec_fmt { u32 size, store, file; const char *dir; };    /* omng_board.h cal_size / cal_store / cal_file / cal_dir */

struct co_goirec_out {
	const char *path;                   /* relative to / ("etc/optic/goi_age") */
	const u8 *data;
	u32 size;
	u32 mode;                           /* the env path's archive modes: 0644 the tables, 0755 goi_age and goi_config */ /*@ W495 */
};

enum co_goirec_res {
	CO_GOIREC_OK = 0,
	CO_GOIREC_E_SIZE = -1,              /* the record is not the row's size */
	CO_GOIREC_E_CRC = -2,               /* the record's own CRC does not match */
	CO_GOIREC_E_NOFILE = -3,            /* the store holds no file */
	CO_GOIREC_E_FILECRC = -4,           /* the file's CRC does not match */
	CO_GOIREC_E_ARCHIVE = -5,           /* gzip / tar */
	CO_GOIREC_E_CONTENT = -6,           /* a member missing, goi_config refused, a file too large, no APD inputs */
};

struct co_goirec {
	u8 tar[CO_GOIREC_TAR_MAX];
	u32 tarlen;
	struct co_goi_member m[CO_GOIREC_MEMBERS];
	u32 nm;
	char cfg[CO_GOIREC_FILE_MAX + 1];
	u32 cfglen;
	char vapd[CO_GOIREC_VAPD_MAX];
	u32 vapdlen;
	bool vapd_built;                    /* the APD table was built from Tref / VAPD_bd_ref (the archive had none) */
	struct co_goirec_out f[CO_GOIREC_NFILES];
};

/* the record rec[0..len) in format fmt -> r->f[0..CO_GOIREC_NFILES). Returns CO_GOIREC_OK or a CO_GOIREC_E_*; *why (may be
 * NULL) = the reason in plain words ("its checksum does not match"), to follow "the calibration record …". Not reentrant: r
 * holds every byte the result points to. */
int co_goirec_extract(struct co_goirec *r, const u8 *rec, u32 len, const struct co_goirec_fmt *fmt, strbuf *why);

/* goi_config text -> the `uci export` form (pmg3000_sim.goi_normal): `config goi '<section>'`, `<TAB>option <key> '<value>'`,
 * a blank line between sections, one '\n' at the end; comments and blank lines dropped; a section / option name of
 * [A-Za-z0-9_] in optional quotes, a value '…', "…" (no quote inside) or bare (no blank, quote or '#'), then an optional
 * comment. 0 and *olen, or < 0 refused (*why: the line number and what is wrong, never the line's text). */
int co_goirec_normal(const char *in, u32 len, char *out, u32 cap, u32 *olen, strbuf *why);

#endif
