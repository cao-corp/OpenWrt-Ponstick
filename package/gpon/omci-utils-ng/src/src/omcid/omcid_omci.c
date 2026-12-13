/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_omci.c — the OMCI codec (PURE tier): baseline (dev-id 0x0A) + extended (0x0B) parse/build.
 * The CRC-32 MIC (framework, 2026-10-13): our built frames carry one (tests round-trip on it), but stock2 neither checks
 * it on receive nor hands one to the driver on send (DATA: msg_handle @0x4095b8 has no CRC test; the send @0x432390
 * passes the body + trailer only, 44 B baseline) — so omci_parse only FLAGS a mismatch (omci_msg.mic_bad) and
 * omci_tx_wire_len says how many bytes go to FIO_GPE_OMCI_SEND.
 *
 * Endianness: the wire is big-endian (DATA: SPEC_transport §1.2/§3.3). This file parses/builds byte-by-byte so the
 * host test (little-endian x86_64) exercises the same code as big-endian MIPS — never a native-struct cast.
 *
 * DATA anchors: the MIC is crc32_aal5 (lib/crc32/crc32.h "ITU-T I.363.5 / OMCI baseline message CRC"), over bytes
 * 0..43 of a baseline frame, stored big-endian at 44..47. Device id / MT flags / frame geometry: omcid.h (cited).
 */
#include "omcid.h"
#include "crc32/crc32.h"
#include <string.h>
#include <errno.h>


u32 omci_mic_baseline(const u8 *buf44)
{
	return crc32_aal5(buf44, OMCI_BASELINE_LEN - OMCI_MIC_LEN);   /* over bytes 0..43 */
}

int omci_parse(const u8 *buf, u32 len, struct omci_msg *m)
{
	u8 dev;
	if (!buf || !m || len < OMCI_HDR_LEN)
		return -EINVAL;
	memset(m, 0, sizeof *m);
	dev = buf[3];
	if (dev != OMCI_DEV_BASELINE && dev != OMCI_DEV_EXTENDED)
		return -EPROTO;                 /*@ unknown device id: drop (SPEC_transport §4.2) */

	m->tci      = get_be16(buf);
	m->mt       = buf[2];
	m->dev_id   = dev;
	m->class_id = get_be16(buf + 4);
	m->instance = get_be16(buf + 6);
	m->action   = (u8)(m->mt & OMCI_MT_ACTION);
	m->ar       = (m->mt & OMCI_MT_AR) != 0;
	m->ak       = (m->mt & OMCI_MT_AK) != 0;
	m->db       = (m->mt & OMCI_MT_DB) != 0;
	m->extended = dev == OMCI_DEV_EXTENDED;

	if (!m->extended) {
		/*@ baseline: header + 32 content bytes. The MIC is NOT checked (framework, 2026-10-13, orchestrator + DATA:
		 * stock2's msg_handle @0x4095b8 tests only AK, DB, the action range 4..29 and the device id; the harness's
		 * wrong-MIC control frame is answered). A mismatch only sets mic_bad (a diagnostic counter in the daemon).
		 * OMCID-FIX(short baseline frame): a frame shorter than 40 bytes is dropped — stock2 would read the rest of
		 * its message buffer (the driver never posts one: GEM OMCI frames are 48 bytes). */
		if (len < OMCI_HDR_LEN + OMCI_BASELINE_CONTENT)
			return -EBADMSG;
		if (len >= OMCI_BASELINE_LEN)
			m->mic_bad = get_be32(buf + OMCI_BASELINE_LEN - OMCI_MIC_LEN) != omci_mic_baseline(buf);
		m->content     = buf + OMCI_HDR_LEN;
		m->content_len = OMCI_BASELINE_CONTENT;
	} else {
		/*@ extended: bytes 8-9 = content length (BE), content at byte 10, the MIC after the content.
		 * DATA (stock2 msg_handle @0x40961a-0x40962c): a length >= 1967 is "Extended message is too long" -> dropped.
		 * OMCID-FIX(short extended frame): a frame shorter than 10 + length is dropped (stock2 would read past it).
		 * The MIC, when present, only sets mic_bad. */
		u32 clen;
		if (len < OMCI_EXT_HDR_LEN)
			return -EBADMSG;
		clen = get_be16(buf + OMCI_HDR_LEN);
		if (clen >= 1967u || len < OMCI_EXT_HDR_LEN + clen)
			return -EBADMSG;
		if (len >= OMCI_EXT_HDR_LEN + clen + OMCI_MIC_LEN)
			m->mic_bad = get_be32(buf + OMCI_EXT_HDR_LEN + clen) != crc32_aal5(buf, OMCI_EXT_HDR_LEN + clen);
		m->content     = buf + OMCI_EXT_HDR_LEN;
		m->content_len = (u16)clen;
	}
	return 0;
}

/* (framework) the bytes FIO_GPE_OMCI_SEND carries (DATA: stock2 omci_api send 0x432390): baseline = the 40-byte message
 * + the trailer 00 00 00 28 (the length word is 44, the exchange 48 — harness `SEND len=44 xlen=48`); extended = the
 * header + length + content, NO MIC (the length word = 10 + content; stock2's size function 0x409d74 caps the content
 * at 1966 and the send refuses >= 1980). Our frames are built with the MIC; it is simply not handed over. */
u32 omci_tx_wire_len(const u8 *frame, u32 len)
{
	u32 clen;
	if (!frame || len < OMCI_HDR_LEN)
		return 0;
	if (frame[3] == OMCI_DEV_BASELINE)
		return len >= OMCI_HDR_LEN + OMCI_BASELINE_CONTENT + 4u ? OMCI_HDR_LEN + OMCI_BASELINE_CONTENT + 4u : 0;
	if (frame[3] != OMCI_DEV_EXTENDED || len < OMCI_EXT_HDR_LEN)
		return 0;
	clen = get_be16(frame + OMCI_HDR_LEN);
	if (clen > 1966u)
		clen = 1966u;
	return len >= OMCI_EXT_HDR_LEN + clen ? OMCI_EXT_HDR_LEN + clen : 0;
}

bool omci_rsp_wants_reply(const u8 *frame, u32 len)
{
	return frame && len > 2 && (frame[2] & OMCI_MT_AK) != 0;
}

int omci_frame_baseline(u8 *buf48, u16 tci, u8 mt, u16 class_id, u16 instance, const u8 *content, u32 clen)
{
	if (!buf48 || clen > OMCI_BASELINE_CONTENT)
		return -EINVAL;
	memset(buf48, 0, OMCI_BASELINE_LEN);
	set_be16(buf48, tci);
	buf48[2] = mt;
	buf48[3] = OMCI_DEV_BASELINE;
	set_be16(buf48 + 4, class_id);
	set_be16(buf48 + 6, instance);
	if (content && clen)
		memcpy(buf48 + OMCI_HDR_LEN, content, clen);
	/* content bytes 8..39 already zero-padded; trailer at 40..43 */
	set_be32(buf48 + OMCI_HDR_LEN + OMCI_BASELINE_CONTENT, OMCI_BASELINE_TRAILER);
	set_be32(buf48 + OMCI_BASELINE_LEN - OMCI_MIC_LEN, omci_mic_baseline(buf48));
	return OMCI_BASELINE_LEN;
}

/*@ stock2 0x409538 (the response header from the request; callers msg_handle 0x4095b8, the action thread @0x409a40 /
 * @0x409a6a and the command pipe's software-upgrade path): TCI copied; the type byte = DB 0, AK = the request's AR, AR 0, the action;
 * the device id, class and instance copied. A baseline (device id 0x0a) response is zeroed whole first (52 bytes);
 * an extended one only clears the type byte — its length field bounds what is sent, as our clen does. */
void omci_rsp_start(struct omci_rsp *rsp, const struct omci_msg *req)
{
	memset(rsp, 0, sizeof *rsp);
	rsp->tci      = req->tci;
	rsp->class_id = req->class_id;
	rsp->instance = req->instance;
	rsp->dev_id   = req->dev_id;
	rsp->extended = req->extended;
	/*@ mt = action with AK set, AR cleared (DATA: SPEC_transport §1.4 "AK=AR(req)", AR=0). */
	rsp->mt = (u8)((req->mt & OMCI_MT_ACTION) | (req->ar ? OMCI_MT_AK : 0));
}

void omci_rsp_put_bytes(struct omci_rsp *rsp, const u8 *p, u32 n)
{
	u32 cap = rsp->extended ? OMCI_EXT_CONTENT_MAX : OMCI_BASELINE_CONTENT;
	if (rsp->overflow)
		return;
	if (rsp->clen + n > cap) {
		rsp->overflow = true;
		return;
	}
	if (p && n)
		memcpy(rsp->content + rsp->clen, p, n);
	rsp->clen += n;
}

void omci_rsp_put_u8(struct omci_rsp *rsp, u8 v)
{
	omci_rsp_put_bytes(rsp, &v, 1);
}

void omci_rsp_put_be16(struct omci_rsp *rsp, u16 v)
{
	u8 b[2];
	set_be16(b, v);
	omci_rsp_put_bytes(rsp, b, 2);
}

int omci_rsp_finalize(const struct omci_rsp *rsp, u8 *buf, u32 cap, u32 *out_len)
{
	if (!rsp || !buf || !out_len)
		return -EINVAL;
	if (rsp->overflow)
		return -ENOBUFS;

	if (!rsp->extended) {
		if (cap < OMCI_BASELINE_LEN)
			return -ENOBUFS;
		/* the staged content is already <= 32 B (put latched overflow); pad to 32 inside the frame */
		if (omci_frame_baseline(buf, rsp->tci, rsp->mt, rsp->class_id, rsp->instance,
					rsp->content, rsp->clen) < 0)
			return -EINVAL;
		*out_len = OMCI_BASELINE_LEN;
		return 0;
	}
	/*@ extended: header(10) + content + MIC(4). TODO (§2.3 residual): the extended attribute layout is not
	 * byte-pinned; this frames the generic header/length/MIC correctly, which is all the skeleton needs. */
	{
		u32 frame = OMCI_EXT_HDR_LEN + rsp->clen + OMCI_MIC_LEN;
		if (cap < frame)
			return -ENOBUFS;
		memset(buf, 0, frame);
		set_be16(buf, rsp->tci);
		buf[2] = rsp->mt;
		buf[3] = OMCI_DEV_EXTENDED;
		set_be16(buf + 4, rsp->class_id);
		set_be16(buf + 6, rsp->instance);
		set_be16(buf + OMCI_HDR_LEN, (u16)rsp->clen);
		if (rsp->clen)
			memcpy(buf + OMCI_EXT_HDR_LEN, rsp->content, rsp->clen);
		set_be32(buf + OMCI_EXT_HDR_LEN + rsp->clen, crc32_aal5(buf, OMCI_EXT_HDR_LEN + rsp->clen));
		*out_len = frame;
		return 0;
	}
}
