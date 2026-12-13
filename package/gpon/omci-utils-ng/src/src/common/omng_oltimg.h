/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omng_oltimg.h — THE OLT IMAGE STREAM's wire format (W1451 FWC): an OLT-pushed image leaving the module WHILE IT ARRIVES, whatever
 * its size. omcid offers each download on a unix socket (OMNG_OLTIMG_SOCK) from a bounded ring (omcid_swstream.h); its readers are
 * `omng olt_image follow [--wait]` (stdout = the image) and `omng olt_image sink` (the transport the owner configured). PURE: the
 * framing and an incremental decoder, no I/O — linked by omcid (it reads a sink's report frames with it) and by the applet.
 *
 * A FRAME = type (1 byte) + payload length (3 bytes, big-endian, <= OMNG_OLTIMG_FRAME_MAX) + the payload.
 *   omcid -> reader
 *     'H' hello     text: "omcid-olt-image 1 state=<idle|downloading> received=<bytes>"  — always the first frame
 *     'L' late      text: "received=<bytes> declared=<bytes>" — the reader came after the download's first byte: this download
 *                   cannot be followed whole; the reader is kept for the NEXT one (a reader without --wait leaves)
 *     'S' start     8 bytes: instance (1), extended (1), 0, 0, declared size (4, BE) — a download begins
 *     'D' data      the image's next bytes, in order, exactly the bytes the End's CRC is computed over
 *     'E' end       text: "outcome=<stored|rejected|crc_mismatch|size_mismatch|timeout|aborted> received=<bytes>
 *                   declared=<bytes> crc_olt=<8 hex|-> format=<name> version=<text|-> how=<source|unknown>" — the last frame
 *     'T' truncated text: "why=<words> at=<bytes>" — THIS reader fell behind (or the ring could not be had): the copy is lost, the
 *                   download goes on for the OLT; the last frame
 *   reader -> omcid
 *     'R' report    text: "target=<url without credentials> state=<waiting|sending|done|failed> bytes=<n> error=<words|->"
 *                   (the sink's state, shown in olt_requests.json sw_download.sink)
 * Text payloads are printable ASCII, fields separated by one space; a value never holds a space except `why` / `error`, which run
 * to the end of the frame. */
#ifndef OMNG_OLTIMG_H
#define OMNG_OLTIMG_H

#include "base/base.h"

#define OMNG_OLTIMG_SOCK      "/var/run/omci-ng/olt_image.stream"
#define OMNG_OLTIMG_HDR       4u
#define OMNG_OLTIMG_FRAME_MAX 0x10000u     /* a data frame carries one accepted window (<= 0x2010 B) */
#define OMNG_OLTIMG_TEXT_MAX  512u         /* every text frame */

#define OMNG_OLTIMG_HELLO     'H'
#define OMNG_OLTIMG_LATE      'L'
#define OMNG_OLTIMG_START     'S'
#define OMNG_OLTIMG_DATA      'D'
#define OMNG_OLTIMG_END       'E'
#define OMNG_OLTIMG_TRUNC     'T'
#define OMNG_OLTIMG_REPORT    'R'

static inline void omng_oltimg_hdr(u8 *h, u8 type, u32 len)
{
	h[0] = type;
	h[1] = (u8)(len >> 16);
	h[2] = (u8)(len >> 8);
	h[3] = (u8)len;
}

/* the incremental decoder: bytes in any cut; a DATA frame's payload is handed over in the pieces it arrives in (never held), a text
 * frame whole (NUL-terminated). cb's `more` = a DATA frame continues. A frame over the bounds (a text frame > TEXT_MAX, any frame >
 * FRAME_MAX, an unknown type) = the decoder is broken: feed returns -1 from then on */
typedef int (*omng_oltimg_cb)(void *user, u8 type, const u8 *p, u32 n, bool more);
struct omng_oltimg_dec {
	u8   hdr[OMNG_OLTIMG_HDR];
	u32  hn;
	u8   type;
	u32  len, got;
	bool bad;
	char text[OMNG_OLTIMG_TEXT_MAX + 1u];
};
void omng_oltimg_dec_init(struct omng_oltimg_dec *d);
/* 0 = fed; -1 = a malformed frame (the decoder stays broken); the callback's non-zero return stops the feed and is returned */
int  omng_oltimg_feed(struct omng_oltimg_dec *d, const u8 *p, u32 n, omng_oltimg_cb cb, void *user);
/* a "key=value" field of a text frame into out (NUL-terminated; the value ends at the next space, or at the end of the text for
 * `why` / `error`); false when absent */
bool omng_oltimg_field(const char *text, const char *key, char *out, u32 cap);

/* THE FOLLOWER (`omng olt_image follow` / `sink`): the decoder's frames turned into the image's bytes (handed to `out`) and a verdict.
 * The image is COMPLETE only when omcid's End says stored / rejected (CRC and size right), every declared byte came, and the
 * follower's OWN I.363.5 CRC over them equals the OLT's (so a copy is never called whole on omcid's word alone). */
#define OMNG_OLTIMG_F_RUN       0   /* go on */
#define OMNG_OLTIMG_F_COMPLETE  1   /* the image, whole and CRC-checked */
#define OMNG_OLTIMG_F_INCOMPLETE 2  /* the download ended but this copy is not the image (CRC / size / outcome) */
#define OMNG_OLTIMG_F_TRUNCATED 3   /* the copy was lost ('T') */
#define OMNG_OLTIMG_F_IDLE      4   /* no download in progress (a follower without --wait leaves) */
#define OMNG_OLTIMG_F_LATE      5   /* came after the first byte (a follower without --wait leaves) */
#define OMNG_OLTIMG_F_OUTPUT    6   /* `out` failed */
#define OMNG_OLTIMG_F_PROTOCOL  7   /* a malformed stream */
struct omng_oltimg_follow {
	struct omng_oltimg_dec dec;
	bool wait;                       /* --wait: idle / late = keep waiting for the next download */
	bool started;
	u8   instance;
	u32  declared, bytes, crc;       /* crc: running, initial 0xFFFFFFFF (I.363.5, MSB-first 0x04C11DB7) */
	int  verdict;                    /* OMNG_OLTIMG_F_* once decided */
	char end[OMNG_OLTIMG_TEXT_MAX + 1u];   /* the 'E' / 'T' / 'L' text */
	int  (*out)(void *user, const u8 *p, u32 n);   /* 0 = taken */
	void *user;
};
void omng_oltimg_follow_init(struct omng_oltimg_follow *f, bool wait, int (*out)(void *user, const u8 *p, u32 n), void *user);
/* the stream's next bytes: OMNG_OLTIMG_F_RUN, or the verdict (then stop reading) */
int  omng_oltimg_follow_feed(struct omng_oltimg_follow *f, const u8 *p, u32 n);
/* the one summary line (stderr's): bytes, complete / truncated / …, the CRC verdict, the version and how */
void omng_oltimg_follow_summary(const struct omng_oltimg_follow *f, char *out, u32 cap);

#endif /* OMNG_OLTIMG_H */
