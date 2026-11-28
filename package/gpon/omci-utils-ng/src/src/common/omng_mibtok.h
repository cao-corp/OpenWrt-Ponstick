/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_mibtok.h — HOW omcid's TEMPLATE LOADER READS A MIB TEMPLATE'S TEXT: its line reader, its line cut, its tokenizer and its
 * escape decoder (src/omcid/omcid_mibfile.c load_text / line_image; stock2's fgets loop 0x4037b4, its line parser 0x403cf4, its
 * tokenizer 0x403c70 and its inline escape decoder 0x403ea0-0x403f6e), in ONE home so the profile applet's credential scan
 * (src/profile/pf_scan.c) reads a template's text exactly as the loader does (W1334 parts P1c, P1d). PURE: no syscall,
 * host-testable. omcid includes it and calls each at its own site: its code is the same bytes as when these were its own.
 *
 * A LINE (omng_mibtok_getline): the text up to and with its '\n', at most OMNG_MIBTOK_LINE_CAP - 1 bytes (a longer line is read as
 * several lines, as fgets reads it); a NUL byte inside ends what the cut and the tokenizer see (strlen).
 * THE CUT (OMNG_MIBTOK_CUT): the first '#' anywhere (inside quotes too) ends the line; a line shorter than 2 bytes then is skipped
 * (the loader reads no token of it); a trailing '\n' is cut, and then a '\r' before it (stock2 tests the byte before the last
 * whatever the last one was).
 * THE TOKENS (omng_mibtok_next): blank-separated (only ' ': a TAB is a token's byte); a token starting with ' or " runs to the
 * SAME quote — blanks kept, no escape of the quote, the quote ends it even with no blank after it; the token is cut in place. The
 * state persists across one load's lines, as stock2's statics do. A line opening with '[' is a section header, read by the loader
 * without the tokenizer (omcid_mibfile.c omcid_mibfile_section).
 * A TOKEN is decoded here (omng_mibtok_decode), in place:
 *   \0        one 0x00 byte
 *   \s        one blank (0x20)
 *   \xHH      one byte, its two hex digits (either case); a first character that is no hex digit gives 0x00, a second that is
 *             none gives the first digit's value alone (stock2's strtoul("0xHH") stopping at it) — the four characters consumed
 *             either way; a \x with fewer than two characters after it ends the token there
 *   \         as the token's last character ends it
 *   \c        any other character after a backslash: the token cannot be parsed (-1: the loader says "Can't parse token" and the
 *             load fails)
 *   any other byte stands for itself; a decoded length reaching OMNG_MIBTOK_MAX is refused too (-1).
 * A NUMBER token (an attribute of 1, 2, 4 or 8 bytes) is not read here: the loader reads it with strtoul base 0 (decimal, 0x hex, 0
 * octal) into the class's attribute size, big-endian. */
#ifndef OMNG_MIBTOK_H
#define OMNG_MIBTOK_H

#include "base/base.h"
#include <string.h>

#define OMNG_MIBTOK_MAX 255u   /* the decoder's tmp[255]: a decoded length reaching 255 is an error (0x403ec8) */
#define OMNG_MIBTOK_LINE_CAP 1024u   /* stock2's fgets size (0x403810: li a1,1024): a line is at most 1023 bytes */

/* the tokenizer's state across the lines of one load (stock2's statics @0x4a32f0 / @0x4a32f4) */
struct omng_mibtok_state {
	char *end;        /* the end of the last token */
	char *real_end;   /* the last character of the line */
};

/* ONE LINE of text[0..len) from pos (a u32 lvalue, advanced) into buf (OMNG_MIBTOK_LINE_CAP bytes): up to and with its '\n', at most
 * OMNG_MIBTOK_LINE_CAP - 1 bytes, NUL-terminated; n (a u32 lvalue) = the bytes read (omcid_mibfile.c load_text's loop). A statement
 * macro, not a function: omcid's loop compiles to the bytes it compiled to before this home (an inline function's pointer to pos
 * reorders one instruction) */
#define OMNG_MIBTOK_GETLINE(text, len, pos, buf, n)                                  \
	do {                                                                         \
		(n) = 0;                                                             \
		while ((pos) < (len) && (n) < OMNG_MIBTOK_LINE_CAP - 1) {            \
			char c_ = (text)[(pos)++];                                   \
			(buf)[(n)++] = c_;                                           \
			if (c_ == '\n')                                              \
				break;                                               \
		}                                                                    \
		(buf)[(n)] = 0;                                                      \
	} while (0)

/* THE CUT, in place, of buf (a char array or pointer) — '#' ends the line; len (a u32 lvalue) = its length after that: below 2 the
 * line holds no token (nothing else is cut); else a trailing '\n', and then the byte before it when a '\r', are cut (line_image's
 * head, stock2 0x403cfc). A statement macro, as OMNG_MIBTOK_GETLINE: an inline function is one more node of omcid's call graph,
 * which moves where the compiler lays omcid_mibfile.c's functions (measured: the linked omcid's .text in another order) */
#define OMNG_MIBTOK_CUT(buf, len)                                                    \
	do {                                                                         \
		for (char *p_ = (buf); *p_; p_++)                                    \
			if (*p_ == '#') {                                            \
				*p_ = 0;                                             \
				break;                                               \
			}                                                            \
		(len) = (u32)strlen(buf);                                            \
		if ((len) >= 2) {                                                    \
			if ((buf)[(len) - 1] == '\n')                                \
				(buf)[(len) - 1] = 0;                                \
			if ((buf)[(len) - 2] == '\r')                                \
				(buf)[(len) - 2] = 0;                                \
		}                                                                    \
	} while (0)

/* THE TOKENIZER (0x403c70): s != NULL starts a line. Returns the token (cut in place) or NULL. (Not inline: omcid calls it at
 * five sites, as stock2 calls one function; unused where a file includes this header for the decoder alone) */
__attribute__((unused)) static char *omng_mibtok_next(struct omng_mibtok_state *st, char *s)
{
	char *begin, *p;
	char closing = ' ';
	if (s) {
		begin = s;
		st->real_end = s + strlen(s) - 1;
	} else {
		begin = st->end + 1;
	}
	if (begin > st->real_end)
		return NULL;
	while (*begin == ' ')
		begin++;
	if (*begin == '\'' || *begin == '"') {
		closing = *begin;
		begin++;
	}
	for (p = begin; *p; p++) {
		if (*p == closing || p[1] == 0) {
			if (*p == closing)
				*p = 0;
			if (p[1] == 0) {
				p++;
				*p = 0;
			}
			st->end = p;
			break;
		}
	}
	return begin;
}

/* Writes the decoded bytes back over tok (+ NUL); *out_len = decoded length. Returns 0, or -1 = "Can't parse token".
 * \xHH: strtoul("0xHH", 0, 16) — a non-hex digit stops the conversion. */
static inline int omng_mibtok_decode(char *tok, u32 *out_len)
{
	char tmp[OMNG_MIBTOK_MAX];
	u32 pos = 0;
	char *p = tok;
	while (*p) {
		if (pos == OMNG_MIBTOK_MAX)
			return -1;
		if (*p == '\\') {
			if (!p[1])
				break;
			if (p[1] == '0') {
				tmp[pos] = 0;
				p += 2;
			} else if (p[1] == 's') {
				tmp[pos] = ' ';
				p += 2;
			} else if (p[1] == 'x') {
				int h, l;
				if (!p[2] || !p[3])
					break;
				h = hex_digit(p[2]);
				l = hex_digit(p[3]);
				tmp[pos] = (char)(h < 0 ? 0 : l < 0 ? h : h * 16 + l);
				p += 4;
			} else {
				return -1;
			}
		} else {
			tmp[pos] = *p;
			p++;
		}
		pos++;
	}
	if (pos == OMNG_MIBTOK_MAX)
		return -1;
	memcpy(tok, tmp, pos);
	tok[pos] = 0;
	*out_len = pos;
	return 0;
}

#endif
