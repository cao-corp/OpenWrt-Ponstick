/* SPDX-License-Identifier: GPL-2.0-only */
/*@ fh.h — `omng flash_health`: the flash part's OWN health registers, read through the kernel's read-only debugfs door
 * (TASKS #607 item 2; the door: kernel patch 918, DEVIATIONS §F F-FLASH-HEALTH, port_scoping/FLASH_ECC_607_DESIGN.md §D;
 * the registers: W795 port_scoping/FLASH_TELEMETRY_INVESTIGATION.md; document: port_scoping/omci_utils/STATUS_SCHEMA.md §23).
 *
 * The door, /sys/kernel/debug/spi-falcon/flash_health/ (the formats are patch 918's, re-derived from its text):
 *   status     "key value" lines: part (spi-nor's partname for the JEDEC ID, or "unknown"), jedec (hex), the part's
 *              registers ("sr1 0x00" …: S25FL128S sr1 sr2 cr1, W25Q128 and GD25Q64 sr1 sr2 sr3), err_latch ("p_err=N e_err=N" or
 *              "unsupported (why)"), ecc ("supported" or "unsupported (why)"). A read while the part programs/erases: -EBUSY.
 *   unique_id  hex, one line: S25FL128S 128 bits (OTP bytes 0-15), W25Q128 64 bits, GD25Q64 128 bits; -EOPNOTSUPP on an
 *              unknown part.
 *   eccsr      binary, FH_UNITS bytes: byte p = ECCSR[2:0] (bit 2 EECC, bit 1 EECCD, bit 0 ECCDI) of the 16-byte ECC unit at
 *              flash address FH_ECC_MIN + 16 * p. At most 4096 units per read(); a unit whose 16 status copies disagree
 *              ends the read short, and the read that starts AT it fails -EIO; -EBUSY while busy; -EOPNOTSUPP on a part
 *              without internal ECC (the W25Q128, the GD25Q64). ⇒ the reader STREAMS it (FH_READ_MAX-byte preads into one static
 *              buffer: never the whole file in memory — on a 64 MB unit a 1 M-line pipeline once starved the watchdog).
 *   sfdp       binary, FH_SFDP_LEN bytes: the part's SFDP space from address 0 (Macronix c22018, W1129, and GigaDevice
 *              c84017, W1435 ZD; -EOPNOTSUPP on every other part). Their status also carries `sfdp present|absent`, the
 *              Macronix status `scur 0x..` (the security register).
 * GigaDevice c84017 (the GD25Q64 of a Zyxel PMG3000-D20B; the door's entry since W1435 ZD, from the GD25Q64C datasheet): sr1 /
 * sr2 / sr3 = RDSR 05h / 35h / 15h (§7.4; S0 WIP, S1 WEL, S2-S6 BP0-BP4, S7 SRP0 | S8 SRP1, S9 QE, S10 SUS2, S11-S13 LB1-LB3,
 * S14 CMP, S15 SUS1 | S20 HPF, S21-S22 DRV0-DRV1, §6), shown as bytes; the quad-enable bit's state is read from sr2 bit 1
 * (fh_qe_set) where the SFDP names that bit. No program/erase fail flag and no internal ECC exist on it (§6): err_latch / ecc
 * "unsupported (… on this part)", exit 1, like the W25Q128. Unique ID: 4Bh, 3 address bytes + 1 dummy byte, 128 bits (§7.28).
 * A part the door does NOT know (`part unknown`: any part outside its table — the GD25Q64 too on a kernel before W1435 ZD,
 * W1434 ZC) gets RDID and RDSR1 inside the door and nothing printed but the 6-byte RDID (a 3-byte-ID part repeats it:
 * c84017c84017) and the two
 * "unsupported (part not recognised)" lines: no register, no unique ID, no SFDP, no ECC file is read for it. What flash_health
 * still says of such a part comes from what spi-nor read at probe and keeps in sysfs (FH_SPI_DEVS/<dev>/spi-nor/: partname,
 * and `sfdp`, spi-nor's copy of the part's SFDP space — a memory read, no flash command): its size and the quad-enable bit's
 * place from the SFDP basic table, never a register value. The door's ECC window is FH_DOOR_END whatever the part's size; a
 * scan ends at the end of the last mtd partition (the kernel cuts every partition at the chip's end) — 8 MiB on a GD25Q64.
 * ECCSR meaning (S25FL128S 001-98283 §7.5.6 / §9.5.1.1, via W795): ECCDI = ECC disabled for that unit (it was programmed more
 * than once — the JFFS2 overlay's units legitimately read 1); EECCD = a single-bit error CORRECTED in the unit's data; EECC =
 * a single-bit error found in the unit's 8-bit ECC code. EECCD/EECC are the bit-rot signal.
 * Macronix c22018 (W1129): nine parts share the ID (MX25L12805D, -35E, -36E, -45E, -35F, -33F, -72F, -73F, -45G); the SFDP
 * space tells most of them apart (fh_sfdp_decode: the tables five datasheets publish), the err_latch flags are SCUR P_FAIL
 * (bit 5) / E_FAIL (bit 6) — sticky until CLSR on the E parts, the LAST program/erase on the F/G parts, and also set by a
 * program/erase into a protected area; SR1 = SRWD (7) QE (6) BP3-0 (5:2) WEL WIP; SCUR bit 7 WPSEL (individual block protection
 * mode, OTP: every block locked at power-up), bit 1 LDSO, bit 0 the secured-OTP factory lock.
 *
 * PURE tier (host + MIPS): parse the door's texts, /proc/mtd, the mounts table; build the scan plan; account a scan's bytes;
 * decide the exit code; render (JSON section + human text). The program (flash_health.c) only opens files O_RDONLY.
 */
#ifndef FH_H
#define FH_H

#include "base/base.h"
#include "str/str.h"
#include "mtd/mtd.h"

#define FH_VERSION          "1"
#define FH_DEBUGFS          "/sys/kernel/debug"
#define FH_DIR              FH_DEBUGFS "/spi-falcon/flash_health"
#define FH_SPI_DEVS         "/sys/bus/spi/devices"
#define FH_ECC_MIN          0x000C0000u                  /* the door's first unit: image0 on (mtd0 + mtd1 are never addressed) */
#define FH_DOOR_END         0x01000000u                  /*@ the door's eccsr window ends here (patch 918 FALCON_SFLASH_WIN_SIZE,
                                                            16 MiB), whatever the part's size: never the part's end */
#define FH_ECC_UNIT         16u
#define FH_UNITS            ((FH_DOOR_END - FH_ECC_MIN) / FH_ECC_UNIT)    /* 999424 = the eccsr file's size */
#define FH_READ_MAX         4096u                        /* the door's per-read() cap, and our buffer */
#define FH_BUSY_RETRIES     150u                         /* per read: 150 x 20 ms = 3 s > an S25FL128S 256 KB erase (2.6 s max) */
#define FH_BUSY_SLEEP_MS    20u
#define FH_UNREADABLE_MAX   4096u                        /* -EIO units before the scan gives up (a wrong address width would make
                                                            EVERY unit fail: 999,424 one-unit reads) */
#define FH_LIST_MAX         32u                          /* ecc_events / unreadable_units entries kept */
#define FH_RUNS_MAX         64u                          /* runs kept */
#define FH_MTD_MAX          32u

#define FH_SFDP_LEN         512u                         /* the door's sfdp file */
#define FH_SFDP_HDRS        8u                           /* parameter headers decoded at most */

#define FH_ECCDI            0x01u
#define FH_EECCD            0x02u
#define FH_EECC             0x04u
#define FH_ECCSR_MASK       0x07u

/* ---------------------------------------------------------------------------------------------- the status file */
struct fh_status {
	bool have_part, part_known;        /* part line seen; its value is not "unknown" */
	char part[32];
	char jedec[16];                    /* hex, as printed (6 bytes = 12 digits at most) */
	s32 sr1, sr2, sr3, cr1, scur;      /* -1 = not printed for this part */
	s32 sfdp;                          /* the `sfdp` line: 1 present, 0 absent, -1 none (not a Macronix c22018) */
	bool latch_seen, latch_supported;
	s32 p_err, e_err;                  /* 0/1, -1 unsupported */
	char latch_reason[96];             /* the text in "unsupported (…)", "" when supported */
	bool ecc_seen, ecc_supported;
	char ecc_reason[96];
	u32 unknown_keys;                  /* lines whose key we do not know (a newer kernel): counted, never echoed */
};
/* 0 parsed · -1 malformed (no part/jedec/err_latch/ecc line, or a known key with a value of the wrong shape) */
int fh_parse_status(const char *text, struct fh_status *s);
/* unique_id: the hex digits (lowercased) into hex[cap]; returns the ID's bits (8..128) or -1 (not even-length hex, 2..32 digits) */
int fh_parse_uid(const char *text, char *hex, u32 cap);
/* the first line of a sysfs attribute ("s25fl128s1\n"), trimmed, into out; false when empty or not a token */
bool fh_parse_line(const char *text, char *out, u32 cap);
/* /proc/mounts: is a debugfs mounted at FH_DEBUGFS? */
bool fh_debugfs_mounted(const char *mounts);

/* --------------------------------------------------------------------------------------------- the sfdp file */ /*@ W1129 */
struct fh_sfdp_hdr { u16 id; u8 major, minor, dwords; u32 ptr; };
struct fh_sfdp {
	bool signature;                    /* "SFDP" at 0 (JESD216); false: every field below is unset */
	u8 major, minor;                   /* the SFDP revision */
	u32 nhdr;                          /* parameter headers the space declares (NPH + 1) */
	u32 ndec;                          /* … decoded (inside the bytes, at most FH_SFDP_HDRS) */
	struct fh_sfdp_hdr hdr[FH_SFDP_HDRS];
	s32 bfpt_dwords;                   /* the JEDEC basic table (id 0xff00): its length, -1 absent or outside the bytes */
	s8 r112, r122, r114, r144, r222, r444;   /* fast reads it declares (1/0), -1 unknown */
	s32 op114, dummy114;               /* the 1-1-4 opcode and its dummy clocks, -1 unknown */
	s32 qer;                           /* DWORD15[22:20] (quad enable requirement), -1 when the table is shorter */
	bool has_4bait;                    /* a 4-byte address instruction table (id 0xff84) */
	u64 density;                       /* the part's size in bytes (BFPT DWORD2), 0 unknown */
	const char *qe_reg;                /* where spi-nor sets the quad-enable bit for this QER: "sr1" / "sr2", NULL none or unknown */
	s8 qe_bit;                         /* … its bit, -1 with qe_reg NULL */
	const char *qe_from;               /* "sfdp" (the QER names it) | "spi-nor default" (a QER value spi-nor 6.18 reserves: it keeps
	                                      its default SR2 bit 1), NULL with qe_reg NULL */
	s8 mx_suspend;                     /* the Macronix table (id 0xffc2): program+erase suspend supported (1/0), -1 none */
	const char *match;                 /* the c22018 part whose PUBLISHED table this is, NULL none (fh_sfdp_match) */
};
/* decode n bytes of an SFDP space (the door's sfdp file or spi-nor's copy); returns 0, or -1 when n < 8 (not even a header) */
int fh_sfdp_decode(const u8 *b, u32 n, struct fh_sfdp *s);
/* the Macronix c22018 part whose datasheet publishes this SFDP space's shape, NULL when none (MX25L12835F / -33F / -72F publish
 * none: "contact local Macronix sales channel"); only meaningful for jedec c22018 (fh_sfdp_for_part clears it on any other) */
const char *fh_sfdp_match(const struct fh_sfdp *s);
/* the decoded space against the part it came from: `match` only on a c22018 (MX_SFDP is Macronix's published tables) */
void fh_sfdp_for_part(struct fh_sfdp *s, const char *jedec);
/* the door's jedec names a Macronix c22018 (its first three bytes) */
bool fh_jedec_mx(const char *jedec);
/* is the quad-enable bit SET, read from the door's registers: a bit in SR1 from the door's sr1 (RDSR1 05h on every part); a
 * bit in SR2 (JESD216's status register 2, read by 35h) from the door's sr2 only on the parts whose door sr2 IS 35h — the
 * W25Q128 and the GD25Q64 (on the S25FL128S it is 07h). 1 set · 0 clear · -1 not known */
int fh_qe_set(const struct fh_sfdp *f, const struct fh_status *st);

/*@ the partitions: lib/mtd's rows (/proc/mtd + each one's sysfs offset, mtd_rows_load — W908 F-E: one parser for every
 * program) */

/* ---------------------------------------------------------------------------------------------------------- the scan */
enum fh_mode { FH_SCAN_NONE = 0, FH_SCAN_LINUX = 1, FH_SCAN_ALL = 2 };
const char *fh_mode_name(int mode);
int fh_mode_parse(const char *s);      /* -1 when not none/linux/all */

struct fh_part {                       /* one mtd partition's share of the scan */
	u32 idx;
	char name[32];
	u64 offset, size;
	u32 u0, u1;                        /* its units inside the scanned range, [u0, u1) */
	u32 units, eccdi, eeccd, eecc, unreadable;
};
struct fh_unit_ev { u32 addr; u8 v; };
struct fh_seg { u32 addr, units; u8 v; };
struct fh_scan {
	int mode;
	bool planned;                      /* the range is known */
	u32 u0, u1;                        /* the scanned unit range [u0, u1) */
	u32 nparts;
	struct fh_part p[FH_MTD_MAX];
	bool done;                         /* every unit of the range was read or recorded unreadable */
	u32 units, unreadable, eccdi, eeccd, eecc, flagged;
	u32 nev;                           /* units with EECCD or EECC, first FH_LIST_MAX */
	struct fh_unit_ev ev[FH_LIST_MAX];
	bool ev_trunc;
	u32 nunr;
	u32 unr[FH_LIST_MAX];
	bool unr_trunc;
	u32 nruns;                         /* runs of consecutive units with one non-zero ECCSR, first FH_RUNS_MAX */
	struct fh_seg runs[FH_RUNS_MAX];
	bool runs_trunc;
	bool run_open;                     /* runs[nruns - 1] can still grow at unit run_next */
	u32 run_next;
	u32 reads, busy_retries;
	u64 ms;
};
/* the plan: mode ALL = every unit of the door's window up to the end of the last mtd partition (the chip's end: the kernel cuts
 * every partition there; no row = the whole window); mode LINUX = the units of the mtd named "linux" (the slot U-Boot booted — it names the
 * booting slot "linux" in mtdparts). Every partition with a known offset that overlaps the range gets an fh_part, in mtd
 * order. Returns 0, or -1 (LINUX: no "linux" partition with a known offset inside the door's range). */
int fh_scan_plan(struct fh_scan *s, int mode, const struct mtd_row *m, u32 n);
/* account n status bytes of the units [unit, unit + n) */
void fh_scan_feed(struct fh_scan *s, u32 unit, const u8 *b, u32 n);
/* account one unit the door could not read (-EIO) */
void fh_scan_unreadable(struct fh_scan *s, u32 unit);
static inline u32 fh_unit_addr(u32 unit) { return FH_ECC_MIN + unit * FH_ECC_UNIT; }

/* ------------------------------------------------------------------------------------------------------- the run */
#define FH_E_DEBUGFS_NOT_MOUNTED  0x00000001u   /* reason: no debugfs at /sys/kernel/debug (the image's boot mounts it) */
#define FH_E_NO_DOOR              0x00000002u   /*@ reason: debugfs mounted, no spi-falcon/flash_health (a kernel without patch 918) */
#define FH_E_NO_PERMISSION        0x00000004u   /* the door exists, we may not read it (not root) */
#define FH_E_MOUNTS_UNREADABLE    0x00000008u
#define FH_E_STATUS_BUSY          0x00000010u   /* -EBUSY on every retry */
#define FH_E_STATUS_READ          0x00000020u   /* another read error */
#define FH_E_STATUS_MALFORMED     0x00000040u
#define FH_E_STATUS_UNKNOWN_KEY   0x00000080u   /* informational: a key this reader does not know */
#define FH_E_PART_UNKNOWN         0x00000100u   /* the door does not know the part (no ECC, no latch, no ID) */
#define FH_E_UID_BUSY             0x00000200u
#define FH_E_UID_READ             0x00000400u
#define FH_E_UID_MALFORMED        0x00000800u
#define FH_E_SYSFS_PART_MISSING   0x00001000u   /* informational: spi-nor's partname not found */
#define FH_E_PART_MISMATCH        0x00002000u   /* the door and spi-nor name different parts */
#define FH_E_NO_MTD               0x00004000u   /* informational: /proc/mtd unreadable (no per-partition split) */
#define FH_E_NO_LINUX             0x00008000u   /* --scan linux without a "linux" partition */
#define FH_E_SCAN_UNSUPPORTED     0x00010000u   /* a scan was asked of a part without internal ECC */
#define FH_E_SCAN_BUSY            0x00020000u
#define FH_E_SCAN_READ            0x00040000u   /* eccsr: an error other than -EBUSY / -EIO, or it cannot be opened */
#define FH_E_SCAN_UNREADABLE_MAX  0x00080000u   /* more than FH_UNREADABLE_MAX -EIO units: stopped */
#define FH_E_SCAN_SHORT           0x00100000u   /* eccsr ended before the range did */
#define FH_E_SCAN_REFUSED         0x00200000u   /* eccsr -EOPNOTSUPP although status said "ecc supported" */
#define FH_E_SFDP_BUSY            0x00400000u   /* the sfdp file -EBUSY on every retry */ /*@ W1129 */
#define FH_E_SFDP_READ            0x00800000u   /* … another read error, or fewer than 8 bytes */
#define FH_E_SFDP_MISMATCH        0x01000000u   /* … its signature disagrees with the status's `sfdp present|absent` */
/* the errors that make the exit code 2 */
#define FH_E_HARD (FH_E_NO_PERMISSION | FH_E_STATUS_BUSY | FH_E_STATUS_READ | FH_E_STATUS_MALFORMED | FH_E_UID_BUSY | \
		   FH_E_UID_READ | FH_E_UID_MALFORMED | FH_E_PART_MISMATCH | FH_E_NO_LINUX | FH_E_SCAN_BUSY | FH_E_SCAN_READ | \
		   FH_E_SCAN_UNREADABLE_MAX | FH_E_SCAN_SHORT | FH_E_SCAN_REFUSED | FH_E_SFDP_BUSY | FH_E_SFDP_READ | \
		   FH_E_SFDP_MISMATCH)

struct fh_run {
	bool available;                    /* the door's status file exists */
	bool status_read;                  /* … and was read and parsed */
	struct fh_status st;
	bool uid_read;
	char uid[40];
	s32 uid_bits;                      /* -1 none */
	bool sfdp_read;                    /* an SFDP space was read: the door's (status said `sfdp present|absent`) or spi-nor's copy */
	const char *sfdp_source;           /* "door" | "spi-nor" (a part the door does not know) */
	u32 sfdp_len;
	u8 sfdp_raw[FH_SFDP_LEN];
	struct fh_sfdp sfdp;
	bool sysfs_seen;
	char sysfs_part[32];
	u32 errors;
	u32 busy_retries;                  /* status + unique_id reads */
	struct fh_scan scan;
	u64 cost_ms;
};
/* 0 ok · 1 the door is absent or the part has no ECC / error latch (unsupported) · 2 an error (FH_E_HARD) */
int fh_exit_code(const struct fh_run *r);
/* the reason the door is not available ("debugfs_not_mounted" | "no_door" | "no_permission"), NULL when available */
const char *fh_reason(const struct fh_run *r);
/* the section's value: {"version":1,…} */ /*@ STATUS_SCHEMA §23 */
void fh_render(strbuf *sb, const struct fh_run *r);
/* the human summary (no --json) */
void fh_render_text(strbuf *sb, const struct fh_run *r);

#endif
