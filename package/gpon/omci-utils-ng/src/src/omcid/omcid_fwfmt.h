/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_fwfmt.h — the version of an OLT-pushed image read from its CONTAINER (W1451 FWB, after the uImage trailer and the cramfs
 * readers of omcid_fwver.h), and the format-agnostic SHAPE SCAN — both on the stream, in bounded memory, whatever the image's size.
 * PURE tier (host + mips): no file, no syscall; the input is the OLT's, every offset and length is bounded before use.
 *
 * THE TABLE (measured on 128 vendor images + a 46 MB HWNP, port_scoping/a4_specs/W1451_parts/FWP.md §2 and FWB.md §1):
 *   hwnp              "HWNP" at 0: the first item whose version field (item + 288, 64 B) is set; its release string
 *                     V<d>00R<ddd>C<dd>SPC<ddd>… gives ME 7's V<d>R<ddd>C<dd>S<ddd> (DERIVED: one DATA point, an HG8245H's ME 7
 *                     V3R015C10S155) — a release of any other shape gives no version;
 *   header fields     a magic at 0 and the version as a text field at a fixed offset (the first offset that holds one):
 *                     ZTE 99999999 44444444 {36, 76, 292} · "Copyright" {124, 160} · Skyworth "HDR2" {48} · Skyworth
 *                     010064aa78563412 {8208} · V-SOL a000000380000000 {68} · MitraStar "6\0\0\0MSTC" {174, the part after
 *                     the last '_'};
 *   tail formats      Sercomm 2100ff03: the text run that ends the image · D-Link tar (first member "fwu.sh"): in the last
 *                     member, "<model>_<version> -- <date>".
 * The header fields are read from the image's first OMCID_FWVER_HEAD bytes (the cramfs stream holds them); the tail from the
 * last OMCID_FWFMT_TAIL bytes, held here.
 *
 * THE SHAPE SCAN (only when no reader found a version): the versions the two ME 7 instances PRESENT when the download starts give
 * a shape — letter / digit runs (lengths between the two's) and the punctuation as itself — and their common prefix; every
 * maximal run of the shape's characters in the stream that has the prefix and the shape, and is neither presented version, is a
 * candidate. ONE distinct candidate = the version; several = none (never a guess between them). It runs only when the two presented
 * versions differ and share a prefix of at least OMCID_FWFMT_SHAPE_PREFIX characters: measured (FWB.md §1), a shape without such a
 * prefix named a wrong string on 6 of 129 images, among them one a format reader reads right. */
#ifndef OMCID_FWFMT_H
#define OMCID_FWFMT_H

#include "omcid_fwver.h"

#define OMCID_FWFMT_TAIL          16384u   /* the image's last bytes held (D-Link's version: 8,436 / 10,260 B from the end) */
#define OMCID_FWFMT_SHAPE_PREFIX  4u       /*@ the shared prefix the shape scan needs (measured: FWB.md §1) */
#define OMCID_FWFMT_HWNP_ITEMS    64u      /* items looked at (the 35 HWNP measured: 2..13) */

struct omcid_fwfmt_shape {
	bool on;                       /* a shape exists and the prefix rule holds */
	u8   nsh;                      /* 1: one shape (ranges); 2: the two versions' own shapes */
	u8   nt[2];
	struct { char c; u8 lo, hi; } t[2][OMCID_FWVER_LEN];   /* c: 'A' upper, 'a' lower, 'd' digit, else the character itself */
	char v[2][OMCID_FWVER_LEN + 1];  /* the presented versions (text) */
	char pre[OMCID_FWVER_LEN + 1];
	u8   plen;
	char punct[OMCID_FWVER_LEN + 1]; /* the punctuation a run may hold */
};

struct omcid_fwfmt_scan {
	u32  size, pos;
	struct omcid_fwfmt_shape sh;
	char run[OMCID_FWVER_LEN + 1];
	u8   rlen;
	bool rover;                    /* the current run is longer than 14: no candidate */
	u8   ncand;                    /* 0, 1, 2 = several */
	char cand[OMCID_FWVER_LEN + 1], cand2[OMCID_FWVER_LEN + 1];
	u32  cand_at;                  /* the first candidate's offset */
	u8   tail[OMCID_FWFMT_TAIL];   /* image bytes [size - TAIL, size) (or [0, size)); touched only by a download */
};

/* a new download of `size` bytes; v0 / v1 = the 14-byte versions the two instances present (NUL-padded; NULL = none); shape_on =
 * the scan may run (it still needs the prefix rule) */
void omcid_fwfmt_init(struct omcid_fwfmt_scan *s, u32 size, const u8 *v0, const u8 *v1, bool shape_on);
/* the download's next n bytes, in order */
void omcid_fwfmt_feed(struct omcid_fwfmt_scan *s, const u8 *p, u32 n);
/* THE TABLE over the head bytes (hn of them) and the held tail: fills *r's format / source / version / derived / release / why when a
 * format is recognised (true = a version); false with r->format untouched when none matches */
bool omcid_fwfmt_table(const u8 *head, u32 hn, const struct omcid_fwfmt_scan *s, struct omcid_fwver *r);
/* THE SHAPE SCAN's result (closes the last run): true = one candidate, in r->version (source SHAPE); else r->why AMBIGUOUS when
 * several were seen (r untouched otherwise). `ran` = the scan was on */
bool omcid_fwfmt_shape(struct omcid_fwfmt_scan *s, struct omcid_fwver *r, bool *ran);

#endif /* OMCID_FWFMT_H */
