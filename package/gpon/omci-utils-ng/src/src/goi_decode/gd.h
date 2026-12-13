/* SPDX-License-Identifier: GPL-2.0-only */
/*@ gd.h — `omng goi_decode`: the U-Boot goi_config calibration decoded the way stock 7.5.1 consumes it (TASKS #539).
 *
 * The record of every field's meaning, unit and consumer is port_scoping/a4_specs/W630_goi_config_decode.md. In short
 * (DATA, W630 §1-§4): the per-unit calibration is a gzip'd tar in the env (co_goi.h) holding etc/config/goi_config, the
 * laser reference tables, the APD breakdown table and goi_age. At boot recover_goi (config_onu boot's step R) unpacks it to / and optic (step O) runs the
 * vendor `optic config_apply`, which
 *   1. "sanitizes" etc/config/goi_config ALONE (fn @0x404bb8..0x404fe6: version-gated defaults, the legacy Tref +
 *      VAPD_bd_ref table rebuild, zero/int16/over-current checks, legacy V0K_Tref + Tscal_ref) — modelled in sanitize();
 *   2. loads /etc/config/goi_defaults and then goi_config into ONE key table (fn_402724: the later file overrides, exact
 *      "section.key" match, its own sscanf-pattern parser — NOT libuci) — modelled by gd_load();
 *   3. reads each key with strtod into one of a few stack doubles and converts it (x256, x2048, x2^17/1000 …) into the
 *      ioctl structs goi_cfg / goi_range_cfg / fcsi_cfg / mm_cfg / mpd_cfg / omu_cfg / bosa_rx_cfg / bosa_tx_cfg /
 *      dcdc_apd_cfg; a key missing from BOTH files leaves the stack double of the previous read in the same slot —
 *      modelled by gd_fields[].slot + gd_seq[];
 *   4. expands the CSV tables per Kelvin (interpolation, exp/linear extrapolation) and sends them as goi_table_set.
 * The applet never runs any of that: it decodes, converts with the CLI's own double arithmetic (gd_convert: strtod's
 * double — musl's rounds to nearest, uClibc's may be 1 ulp off for a long decimal — then the same scale and libgcc
 * conversion), and reads the driver's own per-Kelvin table back from /proc/driver/optic/temptable for the curves.
 * PURE core (this header) + MIPS-only mains: goi_decode.c (READ-ONLY: no env write, no setter ioctl, no file write) and
 * goi_normalise.c (the P0/P1 normaliser below: it writes a /tmp copy of goi_defaults and bind-mounts it, nothing else). */
#ifndef GD_H
#define GD_H

#include "base/base.h"
#include "str/str.h"
#include "arena/arena.h"
#include "co_goi.h"

enum gd_conv {
	GD_C_TEXT,      /* no number (CalibrationTimestamp) */
	GD_C_U,         /* __fixunsdfsi(v): trunc, negative -> 0, >= 2^32 -> 0xffffffff */
	GD_C_S,         /* __fixdfsi(v): trunc toward 0, clamped to s32 */
	GD_C_M,         /* __fixunsdfsi(v * num / den) */
	GD_C_R,         /* __fixunsdfsi(round(v * num)) */
	GD_C_RS,        /* __fixdfsi(round(v * num)) */
	GD_C_F,         /* a float the CLI hands to its own table / saturation code: no direct wire */
};
enum gd_wtype { GD_W_NONE, GD_W_U8, GD_W_U16, GD_W_I16, GD_W_U32, GD_W_I32, GD_W_ENUM };

struct gd_field {
	const char *id;         /* "section.key" exactly as the CLI looks it up; "LaserAge" = the goi_age file */
	const char *unit;       /* the unit of the UCI value (vendor comment, checked against the conversion + consumer) */
	u8 conv, wtype;
	u16 slot;               /* the CLI stack double (sp offset) the value is read into */
	u32 num, den;           /* GD_C_M / GD_C_R / GD_C_RS scale */
	u32 mask;               /* the wire bits the CLI actually sends */
	u32 cli;                /* address of the CLI read that feeds the wire (0 = none) */
	u16 woff;               /* wire offset in the struct */
	u16 ctrl;               /* optic_control offset the oracle setter stores it at (0 = none) */
	const char *wstruct, *wfield, *setter, *stored;
	const u32 *readers;     /* (index into gd_fn << 24) | .text address, 0-terminated; NULL = none found */
	const char *note;       /*@ a short machine flag (e.g. "low16_sent"), never prose; meanings live in W630 §4 */
};
extern const char *const gd_fn[];
extern const u32 gd_nfn;
extern const struct gd_field gd_fields[];
extern const u32 gd_nfields;

/* the CLI's read order (main phase, loops expanded): 'R' read, 'C' bosa.LosThreshold (only when LosThreshold_set and
 * _clear both convert to 0), 'B' temperature_tables.VAPD_scal_ref (only when the read just before found nothing), 'X' a
 * struct store that overwrites the slot (a later missing key then has no defined value) */
struct gd_read { char kind; u32 cli; const char *key; u16 slot; };
extern const struct gd_read gd_seq[];
extern const u32 gd_nseq;

/*@ the read sequence's outcome, one per gd_seq entry (the previous-slot rule): GD_R_KV = the key was found (kv), GD_R_PREV = not
 * found, the slot keeps the value of entry `prev`, GD_R_UNDEF = not found and the slot holds no value, GD_R_NOTRUN = skipped.
 * gd_run_seq fills res[0..GD_NRES) over the merged table t (marking every key it reads used) — goi_decode's report and
 * optic's config_apply (optic_cal.c) run this ONE copy (W1355, TASKS #792 X1); gd_eff_text = the text entry i stands for
 * (NULL: none); gd_seq_index = the first entry (kind != 'X') that reads field f, or -1. */
enum { GD_R_NOTRUN, GD_R_KV, GD_R_PREV, GD_R_UNDEF };
#define GD_NRES 256u
struct gd_res { u8 from; const struct gd_kv *kv; s16 prev; };

/* the keys whose presence in goi_config (ALONE) means "calibrated" (optic 0x407188) */
extern const char *const gd_cal_markers[];
extern const u32 gd_ncal_markers;

/* ---- the key table (the CLI's) ---- */
#define GD_MAX_KEYS 256
#define GD_KEYLEN 128          /* "%s.%s" of two %63 fields */
#define GD_VALLEN 64
enum gd_src { GD_SRC_NONE, GD_SRC_DEFAULT, GD_SRC_CAL, GD_SRC_BUILTIN };
struct gd_kv { char key[GD_KEYLEN]; char val[GD_VALLEN]; u8 src; bool used; };
struct gd_tab { struct gd_kv kv[GD_MAX_KEYS]; u32 n; u32 ignored_lines; };
/* parse one file with the CLI's fn_4024a8 rules into t (later files override earlier ones: fn_402418) */
void gd_load(struct gd_tab *t, const char *text, u32 len, u8 src);
/*@ the same, reporting each line the CLI's reader prints "<path>: ignoring line <n> '<line>'" for (stderr): n counts every
 * fgets(512) chunk from 1, skipped comment and blank lines included; line keeps its newline (optic config_apply, W859) */
typedef void (*gd_ignored_fn)(void *ctx, u32 n, const char *line);
void gd_load_ex(struct gd_tab *t, const char *text, u32 len, u8 src, gd_ignored_fn ign, void *ctx);
struct gd_kv *gd_find(struct gd_tab *t, const char *key);
/* the read sequence (struct gd_res above) */
void gd_run_seq(struct gd_tab *t, struct gd_res *res);           /* res: GD_NRES entries */
const char *gd_eff_text(const struct gd_res *res, u32 i);
s32 gd_seq_index(const struct gd_field *f);

/* ---- inputs ---- */
struct gd_in {
	const char *source;            /* "env" | "file" | "rootfs" | "record" */
	const char *value;             /* the env value (NULL: no calibration in the env / not used) */
	const struct co_goi *archive;  /*@ W1434 ZA (source "record"): the five files the board's calibration record yields
	                                  (co_goirec.h), as an unpacked archive — used when value is NULL */
	const char *record_why;        /* source "record", archive NULL: why the record yields nothing (plain words) */
	bool value_present;
	const char *cfg_text; u32 cfg_len;          /* goi_config when not from the value (rootfs source) */
	const char *def_text; u32 def_len; const char *def_path;     /* goi_defaults (NULL = absent) */
	const char *age_text; u32 age_len;          /* goi_age when not from the value */
	const char *tab_text[5]; u32 tab_len[5];    /* CSV tables not in the value: laser_ref, laser_ref_base, vapd_bd,
	                                               rssi1490_corr, text_corr (NULL = absent) */
	const char *proc_text; u32 proc_len;        /* /proc/driver/optic/temptable (NULL = not readable) */
	bool rx_valid; u8 rx[22];                   /* FIO_BOSA_RX_CFG_GET 0x4016cf01 answer */
	s32 rx_err;
	bool normaliser;                            /* this rootfs's bring-up (gpon / an older optic.sh) runs `omng goi_normalise --bind` before
	                                               config_apply: the document models its copy */ /*@ TASKS #544, W645 */
	bool no_legacy_tref;                        /* the board's optic CLI has no legacy V0K_Tref 1255 + Tscal_ref rewrite (the
	                                               G-010S-A, src/common/omng_board.h goi_legacy_tref false): a calibration
	                                               without measurement.V0K_Tref keeps goi_defaults' value and its own Tscal_ref */ /*@ W1178 */
	bool dcdc_old_place;                        /*@ W1435 Z45: the board's firmware runs a calibration's old-place APD DC/DC values
	                                               (src/common/omng_board.h goi_dcdc_old_place, T&W): in the dcdc migration a
	                                               goi_config temperature_tables.VAPD_* beats a goi_defaults dcdc_apd.VAPD_* */
};

/*@ ---- the P0/P1 normaliser (`omng goi_normalise`, TASKS #544; port_scoping/a4_specs/W645_goi_p0p1_normalise.md) ----
 * Some factory calibrations store the power targets P0_n/P1_n under `transmitter`; the CLI reads only `transmit_power`
 * (exact section.key, W630 §3.1) and runs the laser on goi_defaults' values. gd_norm() plans the fix: every
 * transmit_power.P{0,1}_n that goi_config LACKS while goi_config has transmitter.P{0,1}_n is copied, value text verbatim,
 * into an OVERLAY = goi_defaults byte for byte + one appended `config goi 'transmit_power'` block. The CLI loads goi_defaults
 * first and goi_config over it, so the overlay's value is the one read; nothing else the CLI reads changes (re-checked on
 * the overlay itself before it is returned). goi_config and the U-Boot env are never touched (W645 §1-§2 say why).
 * Any doubt — an unparsed line, a NUL, a line the CLI's fgets(512) would split, a value that is not a positive decimal
 * fitting the wire's int16, P0 >= P1 for a power level it changes, an incomplete pair — is a REFUSAL: no overlay. */
#define GD_NORM_MAX 6
enum gd_norm_verdict { GD_NORM_NOTHING, GD_NORM_ADD, GD_NORM_REFUSED };
struct gd_norm {
	u8 verdict;
	const char *why;               /* refusal: a stable code, never prose */ /*@ W645 §3 */
	char why_key[GD_KEYLEN];       /* the key it concerns ("" = none) — never a value */
	u32 n;
	char key[GD_NORM_MAX][32];     /* "transmit_power.P0_0" */
	char val[GD_NORM_MAX][GD_VALLEN];
};
/* cfg/def: the two files (def NULL = absent: a refusal). out (cap >= def_len + 1024) receives the overlay when the verdict
 * is GD_NORM_ADD (*out_len its length; out NULL = plan only, the overlay is still built and re-read in an internal 64 KiB
 * buffer). Not reentrant (static key tables). */
void gd_norm(const char *cfg, u32 cfg_len, const char *def, u32 def_len, struct gd_norm *p, char *out, u32 cap,
             u32 *out_len);

/* Render the whole document into out. Returns 0 (a document — it may carry errors), < 0 when out overflowed. `a` is
 * scratch for the archive parse (>= 64 KiB). */
int gd_render(const struct gd_in *in, struct arena *a, struct co_goi *g, struct gd_tab *t, strbuf *out);

/* ---- the legacy APD breakdown-table rebuild ----
 * An old calibration's temperature_tables.Tref + VAPD_bd_ref make the vendor CLI rewrite goi_table_vapd_bd.csv (its head +
 * one row) and copy VAPD_scal_ref into VAPD_scal_ref_low/_high. gd_render models it in memory — no file is written — and
 * reports it under calibration.stock_rewrites + tables.vapd_bd.rebuilt. gd_vapd_rebuilt() = the CSV text config_apply must
 * read instead of the file, valid until the next gd_render; NULL when the step did not fire (read the file as it is). */ /*@ TASKS #625, W796 */
#define GD_VAPD_TEXT_MAX (16 * 1024 + 64)
const char *gd_vapd_rebuilt(u32 *len);
/*@ true when the last gd_render's phase 1 changed goi_config the way the vendor CLI then REWRITES it (its `n` > 0): the
 * vendor's phase-2 reload reads that rewritten file, which has no line its reader ignores (optic config_apply, W859) */
bool gd_phase1_rewrites(void);

/* ---- the number parser and the CLI's conversion (exposed for the tests) ---- */
/* special: strtod's "inf" / "infinity" / "nan" (any case, after the sign) — GD_INF / GD_NAN, ok stays false (the JSON
 * "value" and the table cells treat it as "no number"); gd_convert gives it the soft-fp result */ /*@ TASKS #631 */
enum { GD_FINITE = 0, GD_INF = 1, GD_NAN = 2 };
struct gd_dec { bool ok, neg, hex, trailing; u8 special; u64 mant; s32 exp; };
void gd_parse_num(const char *s, struct gd_dec *d);          /* strtod's accepted prefix (decimal, 0x integer, inf, nan) */
/* the double strtod gives the CLI for d (its 18 significant digits; ±inf / ±NaN for a special) */
double gd_value(const struct gd_dec *d);
/* the CLI's conversion of d to the 32-bit value before the wire mask; *sat = clamped by __fixuns/__fixdfsi */
bool gd_convert(const struct gd_dec *d, u8 conv, u32 num, u32 den, u32 *out, bool *sat);

#endif
