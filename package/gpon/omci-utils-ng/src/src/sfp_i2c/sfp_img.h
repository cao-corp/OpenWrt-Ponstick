/* SPDX-License-Identifier: GPL-2.0-only */
/*@ sfp_img.h — the PURE half of sfp_i2c: EEPROM image codec, field table, SN parser, checksums, the "is the EEPROM
 * loaded" predicates, and the C-library number parsers stock relies on. Host-testable (no syscalls).
 * Every behaviour cites the stock2 ELF function it reproduces (IMPL_SFP_I2C.md §3 has the addresses). */
#ifndef SFP_IMG_H
#define SFP_IMG_H

#include "base/base.h"

#define SFP_IMG 640                 /* data[] per instance: 0..255 page 0, 256..639 the extra pages */
#define SFP_ENC_MAX 1024            /* an encoded 640-B image is 906..909 chars; room for any name */

/*@ the built-in default images (stock `-d yes`, their checksums corrected): defined ONCE, in sfp_img.c from the generated
 * sfp_defaults.h (W1355, TASKS #792 O3: as static arrays in that header they were linked once per including file) */
extern const u8 sfp_default_a0[256];
extern const u8 sfp_default_a2[384];

/* uClibc strtoul/strtol (C semantics: whitespace, sign, base 0/16 prefixes, overflow -> ULONG_MAX/LONG_MIN/MAX,
 * a leading '-' negates modulo 2^32). *end (may be NULL) = bytes consumed (0 when no digits). */
u32 sfp_strtoul(const char *s, int *end, int base);
s32 sfp_strtol(const char *s, int *end, int base);

/* fn_402f78: "begin-base64 644 <name> " + per 45-byte chunk "@" + base64 + "@====@". Returns the length, 0 if it
 * does not fit (stock returns NULL -> "Base64 encoding error"). */
u32 sfp_encode(char *out, u32 cap, const char *name, const u8 *data, u32 len);
/* fn_403e70: the lenient decoder. Starts after the first '@', skips one '@' before any character, '=' counts as 0
 * (and as padding at positions 3/4), and copies MIN(decoded - padding, 640) bytes to out (the caller pre-fills out
 * exactly like stock does). Returns 0 or -1 (no '@', a byte outside the alphabet, a leftover); *decoded (may be
 * NULL) receives the byte count before the 640 cap (for the S16 "truncated image" log). */
int sfp_decode(const char *str, u8 *out, u32 *decoded);

/*@ the -s index table @0x4069f4: {minor, offset, len, pad} */
struct sfp_field { u8 minor; u16 off; u8 len; s8 pad; };
extern const struct sfp_field sfp_fields[12];
/* the A2 image's IDENTITY bytes — fields 6 equipment id, 7 vendor id, 8 GPON serial, 9 LOID, 10 LOID password (11, the
 * PLOAM password, lies inside 9) and the auth-mode byte A2[232] — copied from src into dst (both whole 640-byte A2 images);
 * true when a byte changed. ONE definition for omng unit_env's restore (ue_a2_identity_from: the stored image's fields:= the
 * backup's) and `sfp_i2c -R ident` (the LIVE EEPROM's fields:= the stored image's). */ /*@ W876 */
bool sfp_a2_identity_copy(u8 *dst, const u8 *src);
/* fn_404788's buffer: str padded with `pad` (or truncated) to len bytes */
void sfp_field_fill(u8 *buf, const struct sfp_field *f, const char *str);
/*@ `-X <hex>` (ours, the byte-safe twin of `-s`; IMPL_SFP_I2C.md §3 X1): the field's bytes as hex digits, exactly 2..2*max
 * of them and an even count, nothing else (no separator, no prefix: the caller — config_onu — writes them so). Returns the
 * byte count (1..max) with out filled, or -1 (out untouched past what was decoded). An argv string ends at its first 0x00;
 * this is how a PLOAM password with a 0x00 inside reaches the field. */
int sfp_hex_bytes(const char *hex, u8 *out, u32 max);
/*@ TASKS #586 (W751, port_scoping/a4_specs/W751_586_loid_clear_auth_mode.md) — the auth-mode byte A2[232] after a write of a
 * LOID field (index 9: the LOID A2[191..214]; 10: the LOID password A2[215..226]). 1 = LOID, 2 = PLOAM password (A2[191..200],
 * which the LOID field overlaps), other = neither (stock's `-g` mirrored the image into the env by it; ours writes nothing, W922).
 * stock2 sets 1 for ANY value, the empty one included (DATA: its ELF in the W472 sandbox, W751 §1), so a LOID set + clear left a
 * unit in "LOID mode" with no LOID and no password in the field. Ours (DEVIATIONS §G, W751 §3):
 *   the written field holds a value (sfp_loid_has_value)         -> 1 (stock)
 *   empty, the mode before was 2 (no LOID was configured)        -> 2 while a password is there (W1036: else 0); index 9 puts
 *                                                                   A2[191..200] back as they were (*pw = pw_before)
 *   empty, before 1, the other LOID field still holds a value    -> 1 (stock: half of the LOID pair remains)
 *   empty, before 1, the other one empty (the LOID is gone)      -> 2 with *pw = env_pw when the env holds a PLOAM password in
 *                                                                   -g's own form and not ten 0x00, else 0; env_known false (the env could not
 *                                                                   be read) -> 1 (stock: undecidable, nothing invented)
 *   empty, before neither                                        -> unchanged (an empty write does not create a mode)
 * a2 = the A2 image AFTER the field was written (>= 227 bytes); *pw = the 10 bytes A2[191..200] must hold now, or NULL. */
bool sfp_loid_has_value(const u8 *p, u32 len);   /* what stock's -g mirrored: first byte not 0x00, every byte before the NUL < 0x80 */
/*@ W1036 (W1044 O1) — THE RULE OF THE AUTH-MODE BYTE: A2[232] says what the field A2[191..200] really holds. 2 (PLOAM password)
 * only while it holds a password — sfp_pw_has_value: a byte other than 0x00, and not the built-in default's 0xff filler; a
 * cleared field (ten 0x00: `-i11 -s ""`, a LuCI clear, factoryreset) is no password and gives the factory mode 0 (DATA: the spare's
 * stored A2[232] = 0, W1044 + W1042 s0), never "password set" (until W1036 every write of field 11 set 2, the clear included: stock2's).
 * sfp_pw_write_mode(pw = the 10 bytes written into field 11, prev = A2[232] before): the mode after it, and *write = whether the
 * field is written at all — false for a CLEAR in LOID mode (prev 1: the bytes are the LOID's, and a password clear has no password
 * to clear; the LOID stays). The LOID rows of sfp_loid_write_mode above follow the same rule wherever they would give 2. Every
 * writer of the byte calls these two: sfp_i2c's set_field (the EEPROM) and patch_stored_image (the stored image before -d yes),
 * config_onu's model of them (creds_reconcile's cr_sim). */
bool sfp_pw_has_value(const u8 *pw);
u8 sfp_pw_write_mode(const u8 *pw, u8 prev, bool *write);
u8 sfp_loid_write_mode(u32 idx, const u8 *a2, u8 prev, const u8 *pw_before, bool env_known, const u8 *env_pw,
		       const u8 **pw);
/* env nPassword in EXACTLY the anchor's form ("0x%02x" x 10, lower case, single spaces: what config_onu's anchors_persist
 * writes, and stock's -g did) -> its 10 bytes. Any other form is refused (false): it is not one the anchor's writer made. */
bool sfp_npw_canon(const char *s, u8 out[10]);
/* the GPON serial the STORED images hold — `sfp_i2c -g`'s rule (stock fn_403f98), ONE copy: -g prints it
 * (sfp_i2c.c get_gpon_sn, its stderr / syslog lines around these calls), config_onu's credential-change check reads it in process
 * (the boot registers it for a blank configuration with no env anchor).
 * sfp_a2_serial(a2 = the decoded A2 image): 1 = out holds A2[233..240] as "%c%c%c%c%02X%02X%02X%02X" (not the default image's
 * 0xff x 8, the first four bytes characters); 0 = the A0 fallback applies (the default serial, or a control byte among the
 * four: *ctrl set); -1 = a byte >= 0x80 among the four (*bad = its index): -g prints nothing at all.
 * sfp_a0_serial(a0 = the decoded A0 image, a0orig = the A0 bytes the IO4 record keeps (NULL: no record), a0v_set = sfp_eeprom's
 * a0_vendor_sn is configured): out = the A0 vendor serial A0[68..83] up to its first space — the record's when there is one,
 * none ("") when the option is set without a record (a host-facing serial never moves the GPON serial). Returns false only
 * for that last case. out >= 24 bytes. */ /*@ W922 (TASKS #657 D2) */
int sfp_a2_serial(const u8 *a2, char *out, int *bad, bool *ctrl);
bool sfp_a0_serial(const u8 *a0, const u8 *a0orig, bool a0v_set, char *out);
/*@ W922 (TASKS #657 D2 step 3): the A2 identity fields whose bytes differ between the STORED image (`stored`: the configuration's
 * view — config_onu writes it from /etc/config/gpon) and the image about to be stored (`now`: what a HOST write left in the
 * EEPROM; the daemon's D7 save). The PLOAM password and the LOID share A2[191..226] (one auth mode, A2[232]): a field counts in
 * the mode `now` is in — the password in mode 2, the LOID pair in mode 1 — and a mode that changed counts as that mode's
 * fields changed; mode 0 names none of them. Both images are >= SFP_IMG bytes. The bits name the option config_onu sets: */
#define SFP_ID_SERIAL 1u           /* gpon.onu.nSerial          A2[233..240] */
#define SFP_ID_PLOAM 2u            /* gpon.onu.ploam_password   A2[191..200], mode 2 */
#define SFP_ID_LOID 4u             /* gpon.onu.omci_loid        A2[191..214], mode 1 */
#define SFP_ID_LPWD 8u             /* gpon.onu.omci_lpwd        A2[215..226], mode 1 */
#define SFP_ID_EQUIP 16u           /* gpon.onu.equipment_id     A2[512..531] */
#define SFP_ID_VENDOR 32u          /* gpon.onu.vendor_id        A2[532..535] */
#define SFP_ID_ALL 63u
u32 sfp_ident_changed(const u8 *stored, const u8 *now);
/* the mask as `config_onu host_identity` takes it: the option names joined by ',' ("nSerial,ploam_password"); "" for 0 */
void sfp_ident_names(u32 mask, char *out, u32 cap);
/* its inverse: a comma list of those names -> the mask; -1 when a name is not one of them (or the list is empty) */
int sfp_ident_parse(const char *list, u32 *mask);
/* fn_4047f8 idx 8: the 8 SN bytes for A2[233..240]. S7 FIX: copies MIN(strlen, 4) raw bytes (stock memcpy'd 4 and
 * read past a shorter string's NUL); everything else — hex pairs, the odd-length "X0" nibble, the 12-char cut — is
 * stock's. */
void sfp_sn_bytes(u8 out[8], const char *str);
/* fn_403a74 over a 96-byte buffer: minor 0 -> [63] = sum(0..62), [95] = sum(64..94); minor 1 -> [95] = sum(0..94) */
void sfp_checksums(u8 *buf96, int minor);
/*@ SFP-CC (DEVIATIONS §G "the EEPROM serves correct checksums"): the sums of an image about to be SERVED, repaired. stock2's
 * `-d yes` loads a stored A0 image as stored, so a wrong CC_BASE (A0[63] = sum of 0..62) or CC_EXT (A0[95] = sum of 64..94) —
 * an image from another firmware, a hand edit, a host's own write — reaches the router as stored, and it reports the module's
 * EEPROM as corrupt (a tester's unit held A0[95] 0xe0 where its bytes sum to 0xa0). minor 0: CC_BASE + CC_EXT; minor 1: CC_DMI
 * (A2[95] = sum of 0..94). The sums are sfp_checksums' (the one computation every writer uses). buf96 >= 96 bytes; old (may be
 * NULL) receives the stored bytes [63, 95] before the repair. Returns the mask of the sums that were wrong (0 = buf untouched). */
#define SFP_CC_BASE 1u
#define SFP_CC_EXT 2u
#define SFP_CC_DMI 4u
u32 sfp_cc_fix(u8 *buf96, int minor, u8 old[2]);

/*@ D8 / S2: has the driver region been LOADED (by `-d yes`)? The driver zeroes it at insmod; `-s` never writes
 * A0[0..19] or A2[0..94], and the daemon's own A2 writes are all >= 96. These are the BYTE halves of the test; the
 * full D8 decision (sfp_i2c.c sfp_region_loaded) also accepts the A0 header as evidence for A2 (the same `-d yes`
 * loads both) and the per-boot marker `-d yes` leaves, because a unit whose STORED image already lost its
 * thresholds (SPEC §5.1 S2 victims, W488 F3) loads an A2 whose bytes 0..39 — or 0..94 — ARE zero. */
bool sfp_thresholds_zero(const u8 *a2);       /* A2[0..39] all zero (published as thresholds_zero) */
/* fn_403998: the A2h alarm (warn 0: thr[0] high / thr[1] low) or warning (warn 1: thr[2] / thr[3]) flags of the five readings v
 * (temperature, supply, bias, TX power, RX power) — SFP-THR-ZERO: a quantity whose four thresholds are all zero raises
 * no flag (stock2 raised its high alarm and warning for any reading above an all-zero table) */ /*@ W1291 */
u16 sfp_ddm_flags(const u16 thr[4][5], int warn, const u16 v[5]);

/* a unit whose STORED A2 thresholds are all zero (an S2 victim) gets the MA5671A factory table
 * back, once, at the boot load (`-d yes`, sfp_i2c.c thr_restore). The table and the identity it is restricted to: */ /*@ D31 (user, 2026-10-01) */
extern const u8 sfp_ma5671a_thresholds[40];  /* A2[0..39], SFF-8472 order (sfp_img.c: provenance, decoded values) */
/* A0 vendor name (A0[20..35]) is "HUAWEI" and part number (A0[40..55]) "MA5671A", each followed only by padding
 * (' ', NUL, 0xFF — the bytes the status file's identity strings trim). Another model, or an A0 renamed by the user,
 * is not an MA5671A for this purpose: its thresholds are never replaced. */
bool sfp_a0_is_ma5671a(const u8 *a0);

/*@ A2 bytes THE UNIT ITSELF rewrites (W488 F4): DDM 96..105 (every pass), 110..111 (daemon start, DDM bit 0, optic
 * events), alarm flags 112..113 and warning flags 116..117 (every pass), 126..127 (daemon start; 127 is also the
 * host's page select). Excluded from the "did the image change" test (S1 for `-s`, D7 for host-write saves), and a
 * save keeps them as the stored image holds them (W862, sfp_img_keep_stored_volatile). Bytes in 96..127 that only the
 * HOST writes (106..109, 114..115, 118..125 — e.g. A2[118] rate select, A2[123..125] password entry) are NOT masked: a
 * host write there is persisted like stock. */
bool sfp_a2_volatile(u32 idx);
/*@ THE one "is this image already stored" test (S1 for `-s`, D7 for the daemon's host-write saves): equal outside the
 * A2 volatile bytes. Bench 2026-09-25 (DATA): between two identical `-s` calls on a running unit A2[96-97,99-101] (DDM)
 * and A2[126-127] changed with no user action — a whole-image compare wrote mtd1 every time. A2[373] (the serial-state
 * byte the daemon derives from env asc0 at start and host command 245 sets) is NOT masked: it is persistent state,
 * stable between daemon starts, and D6 stores it on purpose. */
bool sfp_img_unchanged(int minor, const u8 *live, const u8 *stored);
/* what a save of the A2 image STORES — the live image with every volatile byte as the STORED image (a whole one, as
 * decoded) holds it. The bytes the unit rewrites at run time are a snapshot of no value in the env (`-d yes` loads them, the
 * daemon overwrites every one: 110..111 / 126..127 at its start, the DDM words and flags each pass), so they never enter the
 * env by themselves: a field set and then reverted leaves sfp_a2_info as it was, byte for byte (stock2 stores the live bytes
 * at every save — r659's nosy pass read the residue of a LOID set + clear as an unexplained env change). minor 0: nothing (A0
 * has no volatile byte). Returns whether img changed. */ /*@ W862 */
bool sfp_img_keep_stored_volatile(int minor, u8 *img, const u8 *stored);

/*@ §9 status numbers from the raw word in integers (`-t` prints through them too, TASKS #617). Each prints exactly the digits
 * uClibc's "%.Nf" prints for stock's `-t` float of the same raw word — proven for all 65 536 inputs by test/fp_diff.py
 * against stock2's own libc (its tfmt / vfmt / bfmt lines). Not musl's "%.2f": uClibc rounds an exact tie (raw = 32 mod
 * 64, e.g. 0.125 °C) up on the magnitude where musl rounds it to even; the divisions by 10000 are exact, so integers are
 * the shortest exact form:
 *   temp  (s16)raw / 256 °C, 2 decimals, half-up on the magnitude (the float is exact)  -> "-0.00" kept like uClibc
 *   vcc / tx / rx  raw / 10000, 4 decimals (exact)       bias  raw / 500 = raw*20 / 10000, 4 decimals (exact) */
int sfp_fmt_temp(char *out, u32 cap, u16 raw);
int sfp_fmt_1e4(char *out, u32 cap, u32 v);
/* `sfp_i2c -t`'s value text: stock's "% 3.2f" of the temperature (q 0) or "% 3.4f" of raw / 10000 (q 1:
 * Vcc V, TX / RX mW) or raw / 500 (q 2: bias mA) — ' ' + the formatter above, no space before a '-'; width 3 never pads (every
 * text has at least 4 characters). Proven against uClibc on every raw word by test/fp_diff.py (tfmt / vfmt / bfmt). */ /*@ TASKS #617 */
int sfp_fmt_tval(char *out, u32 cap, int q, u16 raw);

/* sfp_thr.c, NOT sfp_img.c (its dBm is float — log10 + "%.2f", sfp_flt.h — which
 * sfp_img.c's other users do not need).
 * sfp_fmt_thresholds: A2[0..39] (SFF-8472 order: temperature, Vcc, TX bias, TX power, RX power, each {high alarm, low alarm,
 * high warning, low warning}, big-endian u16) as the members of the status `thresholds` object, without the braces:
 * "temperature": { "unit": "C", "high_alarm": { "raw": R, "value": V }, "low_alarm": …, "high_warning": …, "low_warning": … },
 * "vcc" (V), "tx_bias" (mA), then "tx_power" / "rx_power" (uW) whose levels also carry "dbm" (null when raw is 0).
 * raw = the u16 word (temperature too: its value is the SIGNED reading); value = sfp_fmt_temp (2 decimals) / sfp_fmt_1e4
 * (V; mA = raw x 20 / 10000) / raw / 10 (µW, 1 decimal) — exact except temperature; dbm = sfp_fmt_dbm. Returns the length,
 * or 0 (and out = "") when it does not fit in cap. */ /*@ TASKS #545 (W646) */
u32 sfp_fmt_thresholds(char *out, u32 cap, const u8 *a2);
/*@ the dBm `sfp_i2c -t` prints for a power word (0.1 µW units): stock's float operations, musl log10 + "%.2f" (SFP-MUSL-FLOAT:
 * stock's uClibc text on all 65 536 words, 2026-10-15 — test/fp_diff.py `dbm`, test/fp_display_ledger.txt); raw 0 is -inf (the status caller
 * publishes null instead) */
void sfp_fmt_dbm(char *out, u32 cap, u16 raw);

/*@ (r626 D4: the MTD guard's path rule, sfp_exe_is, is omng_env.h's omng_exe_is — the one rule config_onu uses too.) */

/*@ IO4 (W680, harvest decision APPLY, port_scoping/omci_utils/IMPL_EEPROM_VENDOR_FIELDS.md): the six SFF-8472 A0h vendor
 * fields an Expert user may set through /etc/config/sfp_eeprom `default` (uci options a0_vendor_name, a0_vendor_oui,
 * a0_vendor_pn, a0_vendor_rev, a0_vendor_sn, a0_date_code). An EMPTY (or absent) option leaves the field as it is; a set
 * one is written into the EEPROM and the stored image. Field order = the index below. */
enum { SFP_A0V_NAME, SFP_A0V_OUI, SFP_A0V_PN, SFP_A0V_REV, SFP_A0V_SN, SFP_A0V_DATE, SFP_A0V_N };
#define SFP_A0V_MAXLEN 16
struct sfp_a0v_field {
	const char *opt;       /* the uci option in sfp_eeprom.default */
	const char *status;    /* the key the status document (sfp_i2c.json identity) shows it under */
	u8 off, len;           /* A0h byte offset and width */
};
extern const struct sfp_a0v_field sfp_a0v_fields[SFP_A0V_N];
/* sfp_a0v_parse results: */
#define SFP_A0V_SET 0           /* out[0..len) = the bytes to write */
#define SFP_A0V_EMPTY 1         /* leave the field alone */
#define SFP_A0V_E_CHAR (-1)     /* a byte outside printable ASCII 0x20..0x7e */
#define SFP_A0V_E_LONG (-2)     /* longer than the field (trailing spaces are padding and not counted) */
#define SFP_A0V_E_SPACE (-3)    /* starts with a space (SFF-8472: left-aligned) */
#define SFP_A0V_E_OUI (-4)      /* not three hex pairs "xx:xx:xx" */
#define SFP_A0V_E_DATE (-5)     /* not YYMMDD (+ at most a 2-character lot code) */
#define SFP_A0V_E_DATE_RANGE (-6)  /* month not 01..12 or day not 01..31 */
/*@ The configured text of field f -> the field's bytes. ASCII fields: printable ASCII, padded with spaces (0x20) to the
 * width — the padding SFF-8472 prescribes and both MA5671A units' stored images use (DATA: IMPL_EEPROM_VENDOR_FIELDS.md
 * §1). OUI: "xx:xx:xx" (hex, either case) -> 3 bytes. Date code: YYMMDD + an optional 1-2 character lot code, padded
 * with spaces to 8. Trailing spaces of the text are padding (ignored); "" is SFP_A0V_EMPTY. */
int sfp_a0v_parse(u32 f, const char *text, u8 *out);
const char *sfp_a0v_error(int code);   /* the reason of a refusal, in English (logs) */
/* field f of an A0 image as the status shows it (NUL-terminated, cap >= 17): the ASCII fields up to their trailing padding
 * (' ', NUL, 0xFF — the daemon's json_str rule), the OUI as "XX:XX:XX". Characters outside printable ASCII are kept as
 * they are: the caller escapes. Returns the length. */
u32 sfp_a0v_render(u32 f, const u8 *a0, char *out, u32 cap);
/* Put want[f] into a0 (>= 96 bytes) for every field f in `mask` (bit f); when any byte changed, recompute CC_BASE (A0[63])
 * and CC_EXT (A0[95]). Returns the mask of fields whose bytes changed (0 = a0 untouched, checksums included). */
u32 sfp_a0v_apply(u8 *a0, u8 want[SFP_A0V_N][SFP_A0V_MAXLEN], u32 mask);
/* The original-values record (/etc/omci-ng/sfp_a0_original): "sfp_a0_original 1\n" + A0[0..95] as 192 lower-case hex
 * digits + "\n". Format writes it (out >= SFP_A0V_REC_LEN + 1 bytes, NUL-terminated), parse reads it back (true = valid). */
#define SFP_A0V_REC_LEN (18 + 192 + 1)
#define SFP_A0V_RECORD "/etc/omci-ng/sfp_a0_original"     /* the record's path (sfp_i2c.c writes it; -g's rule reads it) */
u32 sfp_a0v_rec_format(char *out, const u8 *a0_96);
bool sfp_a0v_rec_parse(const char *text, u32 n, u8 *a0_96);

/*@ SFP-BR-LANE (TASKS #623, user 2026-10-15; DEVIATIONS §G; IMPL_SFP_I2C.md §BR): A0h byte 12, SFF-8472 "BR, nominal" (units of
 * 100 MBd), advertises the HOST LANE's rate. Both MA5671A units store 12 (1.2 GBd, "1000BASE-LX"), while the lane runs 2.5G
 * auto-detect by default — a host without a quirk for this module reads 1.2 GBd and picks 1G. The Lantiq SDK's answer is
 * sfp_eeprom.sh `bitrate_config` (sgmii_mode 2|5 -> 25, else 10), commented out in stock2 and a no-op there anyway (stock2's
 * `-w` is parse-only, SPEC_SFP_I2C §1.2); it also left CC_BASE stale. Ours: the value goes into the LIVE EEPROM only — derived
 * state, recomputed at every boot load — and the STORED image (sfp_a0_low_128) keeps its own byte 12 (and CC_BASE) through
 * every save (sfp_br_store_view). Override: sfp_eeprom.default.a0_br_nominal. */
#define SFP_BR_OFF 12
#define SFP_BR_25G 25                 /* 2500 MBd: a 2.5G-capable lane */
enum { SFP_BR_SRC_LANE, SFP_BR_SRC_FACTORY, SFP_BR_SRC_OVERRIDE, SFP_BR_SRC_INVALID };
/* the option's text: NULL / "" -> LANE; "factory" -> FACTORY (byte 12 never touched); 1-3 decimal digits whose value is
 * 1..255 -> OVERRIDE with *value; anything else -> INVALID (the caller logs it and follows the lane) */
#define SFP_BR_MIN 1u            /*@ an override's range (gpon_keys.c's form column hands it to LuCI, W1025) */
#define SFP_BR_MAX 255u
int sfp_br_parse(const char *text, u8 *value);
/* lib/falcon.sh falcon_sgmii_mode over the env value (NULL = absent): the text up to its first '=' (falcon_cut_f2's cut)
 * "1"|"sgmii" -> 1, "2"|"sgmii_fast" -> 2, "3"|"serdes" -> 3, "4"|"serdes_noaneg" -> 4, "5"|"sgmii_fast_auto" -> 5, else 0 */
int sfp_sgmii_mode(const char *env_value);
/* the byte a lane mode advertises: 0 (lan.sh's SFP default arm: TBI auto-detect, made 2.5G-capable by omcid's PPTP set-up),
 * 2 (SGMII 2.5G) and 5 (TBI auto-detect 2.5G) -> 25; 1 (SGMII, 1G), 3 / 4 (TBI SerDes 1G) -> `factory` (the stored byte) */
u8 sfp_br_lane_value(int lane_mode, u8 factory);
/* the byte for (src, ovr, lane) over the stored base A0[0..63]: OVERRIDE -> ovr; FACTORY -> base[12]; LANE (and INVALID,
 * which the caller logs) -> sfp_br_lane_value(lane, base[12]) */
u8 sfp_br_want(int src, u8 ovr, int lane, const u8 *base);
const char *sfp_br_why(int src, int lane_mode); /* log text: "for the 2.5G host lane" / "back to the factory value" / … */
const char *sfp_br_src_text(int src);          /* "lane" / "factory" / "override" — the status `source` */
/* Put value into a0[12] (a0 >= 64 bytes). Nothing when a0[12] already holds it. Otherwise a0[12] = value and CC_BASE: base[63] when a0[0..62] now equal base[0..62]
 * (back to the stored bytes exactly), else sum(a0[0..62]). base = A0[0..63] as stored. Returns whether a0 changed. */
bool sfp_br_put(u8 *a0, u8 value, const u8 *base);
/* The A0 image a SAVE stores, from the live one (img >= 64 bytes): when img[12] differs from the stored base[12], byte 12
 * goes back to base[12] and CC_BASE to base[63] if img[0..62] then equal base[0..62], else to img[63] adjusted by the
 * byte-12 difference (a checksum valid over the live bytes stays valid over the stored ones). Returns whether img changed. */
bool sfp_br_store_view(u8 *img, const u8 *base);
/* The per-boot run record (/var/run/omci-ng/sfp_i2c.br, tmpfs), written by `-d yes` and by the daemon on SIGHUP:
 * "sfp_i2c_br 1 <boot_id> <applied 0|1> <src> <value> <lane_mode|-1> <base: A0[0..63] as 128 hex digits>\n".
 * applied = the live byte 12 differs from the stored one because of this rule (the saves then use sfp_br_store_view). */
struct sfp_br { bool applied; int src; u8 value; int lane; u8 base[64]; };
#define SFP_BR_REC_MAX 256
u32 sfp_br_rec_format(char *out, u32 cap, const char *boot_id, const struct sfp_br *b);
bool sfp_br_rec_parse(const char *text, u32 n, const char *boot_id, struct sfp_br *b);

/*@ TASKS #624 (SFP-WP): EEPROM write protection. wp[] = mod_sfp_i2c's per-minor write-protect array, one byte per I2C address
 * 0..255, a SET bit keeps the host's hands off that data bit (the oracle's i2c_eeprom_write_byte polarity, W37 §1.2); our engine
 * enforces it (SFP-TC-WP). The Lantiq SDK's set — sfp_eeprom.sh "activate write protection": `-i 0 -l 128 -p 1`, `-i 256 -l 128
 * -p 1`, `-i 366 -p 2 -m 0x87` (live in the Alcatel G-010S-P image, commented out in Huawei's) — is A0h 0-127 and A2h 0-127 whole
 * bytes, A2h 110 bits 7/2/1/0 (bits 6..3 — soft TX disable, RS(1) state, rate select state, soft rate select — left open).
 * sfp_eeprom.default.write_protect '1' applies it (`-d yes`, the daemon at start and on SIGHUP); '0' / absent = none. */
#define SFP_WP_SDK_END 128u                     /* the SDK set covers 0..127 of both minors */
#define SFP_WP_SDK_110_MASK 0x87u               /* A2h 110: TX_DISABLE state, TX_FAULT state, RX_LOS state, Data_Ready_Bar */
void sfp_wp_sdk(int minor, u8 wp[256]);         /* the SDK set of minor 0 (A0h) / 1 (A2h); 128..255 = 0 */
bool sfp_wp_has_sdk(int minor, const u8 *wp);   /* wp[0..127] == the SDK set's (128..255 not looked at) */
/*@ `-p` (stock's grammar, acted on since #624): index -> minor = index >> 8, start = index & 0xFF (the acting Lantiq tool's own
 * split, Nokia G-010S-A sfp_i2c @0x4024e4/@0x4024e8; `-i 366` = A2h 110); false for a minor other than 0/1 */
bool sfp_wp_index(u32 index, int *minor, u32 *start);
/* wp[] as a JSON array of runs of equal non-zero bytes: [{ "from": a, "to": b, "mask": m }, ...] — at most SFP_WP_RUNS_MAX runs,
 * *more = true when runs were left out. Returns the length (no NUL counted), 0 if it did not fit. */
#define SFP_WP_RUNS_MAX 16u
u32 sfp_wp_runs_fmt(char *out, u32 cap, const u8 wp[256], bool *more);

/*@ W1455 part EE2 (DEVIATIONS §G "sfp_i2c early serve"): env sfp_snapshot — what the module serves, read by mod_sfp_i2c at its init
 * (built in: ~0.5 s) to answer the router until the boot's load. The format of record is the driver's
 * (package/gpon/gpon-sfp-i2c-drv/src/sfp_early.h in the OpenWrt tree; port_scoping/a4_specs/W1455_parts/EE2.md §2): 528
 * characters of standard base64 (no padding) of 396 bytes — "SFPS", version 1, the banks served (bit 0 A0h at 0x50, bit 1 A2h at
 * 0x51), the payload length 384 (big-endian), A0h 0..255, A2h 0..127 (0..95 as served; 96..127 all 0 but A2h 110 = 0x01: the live
 * values not ready, no flag), CRC-32 (zlib's) of bytes 0..391, big-endian. A bank not served is all 0. No credential: A2h 128..639
 * are not in it. test/img_test.c and the driver's test/early_test.c check the same 528-character vector.
 * sfp_snap_bin: bin[0..391] from banks (other bits ignored), a0 (256 bytes; unused when bit 0 is clear) and a2 (>= 96 bytes; bit 1);
 *   bin[392..395] = 0. Returns banks & 3. sfp_snap_seal: the CRC the caller computed (crc32_ieee(0, bin, SFP_SNAP_CRC_OFF)) into
 *   bin[392..395]. sfp_snap_b64: the variable's value, out >= SFP_SNAP_B64 + 1 (NUL-terminated). */
#define SFP_SNAP_VAR "sfp_snapshot"
#define SFP_SNAP_BIN 396u
#define SFP_SNAP_CRC_OFF 392u
#define SFP_SNAP_B64 528u
u8 sfp_snap_bin(u8 banks, const u8 *a0, const u8 *a2, u8 *bin);
void sfp_snap_seal(u8 *bin, u32 crc);
void sfp_snap_b64(const u8 *bin, char *out);

#endif
