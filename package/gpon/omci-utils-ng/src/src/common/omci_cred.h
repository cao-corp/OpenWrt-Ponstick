/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omci_cred.h — THE credential rule (TASKS #632 step 3, W830: moved VERBATIM out of lib_hook's src/omci_io/omio.h when that
 * directory was deleted; the names keep their omio_ prefix). Its users: the recording's export reader (omci_trace --mask,
 * src/trace/trace_dec.c) and its tests, OUR omcid's API (omcid_ubusapi.c: mib.dump's marks) and its log writer, and the copies
 * mib_test.py's `secret set` holds to it (src/mib/test/secret_set.c compiles this header).
 */
#ifndef OMCI_CRED_H
#define OMCI_CRED_H

#include "omci_wire.h"
#include "base/base.h"
#include <string.h>

/*@ ---- THE credential rule (DESIGN_COMPAT_ASSISTANT.md §2.2; DECISIONS D38, 2026-10-18) ----
 * The ring keeps every message AS IT WAS and nothing on the unit masks it (D38). This rule is the CREDENTIAL tier of the
 * ONE classification table that drives the logger's EXPORT: the values that let someone clone the subscription — the GPON
 * serial, the PLOAM password, the LOID and the LOID password — and every other password the OLT provisions, stripped from a
 * report even with the owner's consent (identity strings, MAC / IP addresses and the rest are PERSONAL: mib.uc's DIAG
 * table, stripped only without consent). Applied by omci_trace --mask (the logger's read) and copied, checked, by mib.uc,
 * pon_watch.c and the tests (mib_test.py `secret set`). The rule, in buf[0..48)
 * holding the first min(n, 48) bytes of an OMCI message (n = its real length; bytes past it zero), the header, result and
 * masks never marked:
 *  · ME 256 ONU-G attributes 3 (serial number), 10 (logical ONU ID), 11 (logical password), located by walking the mask
 *    with the ONU-G attribute sizes (baseline Set request, Get response, AVC; the other attributes stay readable); an
 *    attribute past 13 or a message without a mask (create, get next) marks every value from there; bytes past the last
 *    declared attribute (padding) are marked too, and make the record SECRET only when they are not zero;
 *  · ME 247 (ZTE ONT3-G, W681 / #526 Z12-03) attribute 10 (the ONU password a ZTE OLT provisions), walked the same way with
 *    ZTE's own 16 attribute sizes (ISPC12 §4.1: every one known, so nothing past them is unknown);
 *  · ME 6 (circuit pack, W813) attribute 3 (serial number): omcid answers it with the GTC serial number, ONU-G attribute 3's
 *    bytes (both instances, 0x0180 and 0xff01) — walked with the circuit pack's 14 attribute sizes, past them fail closed;
 *    the type, ports, version, vendor id, states and equipment id stay readable;
 *  · ME 65530 (CTC LOID authentication: the LOID and its password) and 148 (authentication security method: user names
 *    and a password): every value byte, whatever the mask. (D38, W815: the IP host MEs 134 / 347 — a MAC, addresses, the
 *    ONT identifier — and the large string 157 are PERSONAL, no longer listed: with consent a report carries them);
 *  · W681 (#526, D12): ME 250 (ZTE extended IP host: PPPoE user name and password, attributes 5 and 6), 65296 (ZTE's PPPoE
 *    test, user name and password at attributes 2 and 3 — Nokia's ONT generic V2 on a Nokia OLT: the numbers collide, so the
 *    WHOLE class on every OLT; over-masking is safe) and 65317 (ZTE's IPoE test, password at attribute 4; Calix numbers a
 *    65317 too): every value byte;
 *  · W1439 (part SM): ME 65323 (FiberHome's PPPoE configuration: two PPPoE user names and their two passwords at attributes
 *    2-5 — the FiberHome-OLT classes of presets/oem_tables/mitrastar_100XNT0b23_4.json) — every value byte. ZTE numbers a
 *    65323 too (its IPTV test result: counters, the client's IP and MAC): the WHOLE class on every OLT, as 65296
 *    (over-masking is safe; a ZTE line's consented report loses those counters, nothing more);
 *  · W1439 (part FHB): ME 65349 (a FiberHome OLT's class beside its PPPoE one: fifteen 25-byte strings whose content no decode
 *    of ours names — unread, so whole; no shipped table or model numbers a 65349) — every value byte;
 *  · a MIB upload next response (header class 2, AK, action 14): the same rules applied to the UPLOADED class;
 *  · fail closed: an extended (0x0B) message carrying values of one of these classes (ONU-G too, whatever its mask: the
 *    extended layouts are not walked), any extended MIB upload next response (its entries are not parsed: every byte after
 *    the first entry's 8-byte header), a device id other than 0x0A/0x0B (every byte after the 8-byte header), and a
 *    value-carrying message type not listed above on one of these classes (every content byte);
 *  · when anything is marked in a baseline message, its CRC (bytes 44..47) is marked too (a CRC over a short secret gives
 *    it away).
 * Static inline here, so the export reader (omci_trace, src/trace/trace_dec.c) and its tests apply ONE rule. */
static inline __attribute__((always_inline)) u32 omio_tr_whole(u32 cls)
{
	return cls == 65530u || cls == 148u || cls == 250u || cls == 65296u || cls == 65317u || cls == 65323u || cls == 65349u;
}
/*@ a walked class's layout — the classes whose secret attributes are found by walking the mask: ONU-G (256), ZTE's ONT3-G
 * (247) and (W813) the circuit pack (6), whose attribute 3 omcid fills with the GTC serial number, the SAME 8 bytes as ONU-G
 * attribute 3 (omcid_me_equip.c omcid_equip_volatile_read, stock2 0x4116b4): its attribute sizes (index 0 = attribute 1),
 * the attributes it knows (bit 15 = attribute 1) and the secret ones; NULL for a class that is not walked. The ONE list of
 * walked classes (omio_tr_walked below asks it). */
static inline __attribute__((always_inline)) const u8 *omio_tr_layout(u32 cls, u32 *sec_out, u32 *known_out)
{
	/* the ONU-G attribute sizes: attributes 1-9 as Lantiq's omcid declares them (struct omci_me_onu_g: 4, 14, 8, 1, 1, 1,
	 * 1, 1, 1), 10-13 per G.988 9.1.1 (logical ONU ID 24, logical password 12, credentials status 1, extended TC-layer
	 * options 2); the secret ones are 3, 10 and 11 */
	static const u8 onu_g_size[13] = { 4, 14, 8, 1, 1, 1, 1, 1, 1, 24, 12, 1, 2 };
	const u32 secret = (1u << (16 - 3)) | (1u << (16 - 10)) | (1u << (16 - 11));
	/*@ ZTE's ONT3-G (ME 247) as ZTE's own ONU firmware declares it, 2015-2021 (ISPC12 §4.1); the secret one is 10 */
	static const u8 ont3_g_size[16] = { 1, 1, 14, 4, 1, 4, 4, 4, 4, 10, 4, 4, 1, 1, 2, 1 };
	const u32 secret247 = (1u << (16 - 10));
	/* the circuit pack (ME 6) as omcid declares it (me751.json, = G.988 9.1.6: type 1, number of ports 1, serial
	 * number 8, version 14, vendor id 4, administrative state 1, operational state 1, bridged or IP 1, equipment id 20,
	 * card configuration 1, T-CONT buffers 1, priority queues 1, traffic schedulers 1, power shed override 4); the secret
	 * one is 3, the serial number (attributes 15-16 do not exist: sizes unknown, fail closed like ONU-G's 14-16) */ /*@ W813 */
	static const u8 cpack_size[14] = { 1, 1, 8, 14, 4, 1, 1, 1, 20, 1, 1, 1, 1, 4 };
	const u32 secret6 = (1u << (16 - 3));
	switch (cls) {
	case OMIO_CLASS_ONU: *sec_out = secret; *known_out = 0xfff8u; return onu_g_size;
	case 247u: *sec_out = secret247; *known_out = 0xffffu; return ont3_g_size;
	case 6u: *sec_out = secret6; *known_out = 0xfffcu; return cpack_size;
	default: *sec_out = 0; *known_out = 0; return NULL;
	}
}

/* 1 for a walked class (omio_tr_layout has its layout) */
static inline __attribute__((always_inline)) u32 omio_tr_walked(u32 cls)
{
	u32 sec, known;
	return omio_tr_layout(cls, &sec, &known) != NULL;
}

/*@ ⛔ THE PER-ATTRIBUTE RULE (W813; D38, W815) — ONE answer to "is attribute a (G.988 numbering 1-16) of class cls a
 * CREDENTIAL, stripped from the logger's export in both consent modes?": every attribute of a whole class
 * (omio_tr_whole), the secret ones of a walked class (omio_tr_layout) and, failing closed, every attribute past the ones a
 * walked class knows (ONU-G 14-16, the circuit pack's 15-16). The walk below applies exactly this (trace_test R17 checks
 * the walk against it attribute by attribute); mib.uc SECRET_ALL / SECRET_ATTRS (mib.json's `secret` mark, which every
 * stripper acts on) and pon_watch.c cred_attr are COPIES that omci-utils-ng mib_test.py
 * `secret set` compares with this function, compiled, over every class 0-65535 x attributes 1-16 — a class or an attribute
 * added here alone fails it; tester_report.py's cred_attr (the REPO's scrub before a commit, D12) must be a superset.
 * Nothing on the unit masks with it (D38): omcid's ubus API, the omcid.omci events and the virtual MEs carry every value. */
static inline __attribute__((always_inline)) u32 omio_secret_attr(u32 cls, u32 a)
{
	u32 sec, known;
	if (a < 1u || a > 16u) return 0;
	if (omio_tr_whole(cls)) return 1;
	if (!omio_tr_layout(cls, &sec, &known)) return 0;
	return (((sec | ~known) & 0xffffu) >> (16u - a)) & 1u;
}

/* Message kinds that carry no attribute value (by message type, per AR/AK kind): requests delete 6, get 9, test 18,
 * synchronize time 24, reboot 25, get next 26, get current data 28; responses create 4, delete 6, set 8, test 18,
 * synchronize time 24, reboot 25; the alarm notification 16. Every other kind on a sensitive class goes through the rule
 * (the ones it does not understand are marked whole: fail closed). */
#define OMIO_TR_NOVAL_AR ((1u << 6) | (1u << 9) | (1u << 18) | (1u << 24) | (1u << 25) | (1u << 26) | (1u << 28))
#define OMIO_TR_NOVAL_AK ((1u << 4) | (1u << 6) | (1u << 8) | (1u << 18) | (1u << 24) | (1u << 25))
#define OMIO_TR_NOVAL_N  (1u << 16)
static inline __attribute__((always_inline)) u32 omio_tr_noval(u32 kind, u32 act)
{
	u32 set = kind == OMIO_MT_AR ? OMIO_TR_NOVAL_AR : kind == OMIO_MT_AK ? OMIO_TR_NOVAL_AK : kind == 0u ? OMIO_TR_NOVAL_N : 0u;
	return (set >> act) & 1u;
}

/* map[lo..hi) = 1 (clipped to the lim bytes held; map may be NULL: only the answer). 1 = a non-empty range: SECRET even when
 * the bytes are 0 (the rule applied; whether the value happened to be zero is not the reader's business) */
static inline u32 omio_tr_mark(u8 *map, u32 lo, u32 hi, u32 lim)
{
	if (hi > lim) hi = lim;
	if (lo >= hi) return 0;
	if (map)
		for (; lo < hi; lo++) map[lo] = 1;
	return 1;
}

/* the values of class cls starting at vstart (mask = its attribute mask, or 0x10000 = "no mask in this message type":
 * every value byte), up to end; ext = extended; lim = the bytes b holds */
static inline u32 omio_tr_values(const u8 *b, u8 *map, u32 cls, u32 mask, u32 vstart, u32 end, u32 ext, u32 lim)
{
	u32 sec, known, off, a, f = 0;
	const u8 *size;
	if (vstart >= end) return 0;
	if (omio_tr_whole(cls)) return omio_tr_mark(map, vstart, end, lim);
	size = omio_tr_layout(cls, &sec, &known);
	if (!size) return 0;
	if (ext) return omio_tr_mark(map, vstart, end, lim);                 /* extended: the layout is not walked */
	if (mask & 0x10000u) return omio_tr_mark(map, vstart, end, lim);     /* no mask (create, get next): every value */
	off = vstart;
	for (u32 bits = mask & known; bits && off < end; bits &= ~(0x8000u >> a)) {      /* set bits of the known ones, in order */
		a = (u32)__builtin_clz(bits) - 16u;                     /* attribute a + 1 (bits holds 16 bits) */
		if ((0x8000u >> a) & sec) f |= omio_tr_mark(map, off, off + size[a] < end ? off + size[a] : end, lim);
		off += size[a];
	}
	if (off >= end) return f;
	if (mask & ~known & 0xffffu) return f | omio_tr_mark(map, off, end, lim);   /* ONU-G attributes 14-16: sizes unknown, fail closed */
	/* past the last attribute: padding (0 from omcid). Marked too, SECRET only when it is not zero — so nothing an OLT or a
	 * bug placed after the declared attributes leaves the unit unmasked */
	{
		u32 z = 0, i;
		for (i = off; i < end && i < lim; i++) z |= b[i];
		omio_tr_mark(map, off, end, lim);
		return f | (z != 0);
	}
}

/*@ THE RULE above, on b[0..lim) — the first lim bytes of an n-byte message as a recording holds them (the version-2 ring: 48,
 * zero past n; TASKS #632 N2.6, omcid's log: the whole message, lim = n). map (NULL, or lim bytes the caller zeroed) gets 1
 * at every byte to mask. Returns 1 when the message carries a credential (the record's OMIO_TRF_SECRET), else 0. Reads b
 * only; lim bytes at most. A baseline message's layout is fixed (content 8..40, the CRC 44..48: the same marks whatever lim);
 * an extended one's fail-closed marks run to the end of what is held (the whole message in omcid's log). */
static inline u32 omio_trace_secret_map_n(const u8 *b, u32 n, u32 lim, u8 *map)
{
	u32 nb = n < lim ? n : lim, ext, c0, end, mt, act, kind, cls, f = 0;
	if (nb < 8u) return 0;
	if (b[3] != OMIO_DEV_BASE && b[3] != OMIO_DEV_EXT) return omio_tr_mark(map, 8, lim, lim);
	ext = b[3] == OMIO_DEV_EXT;
	c0 = ext ? 10u : 8u;
	end = ext ? lim : 40u;
	mt = b[2];
	act = mt & OMIO_MT_ACTION;
	kind = mt & (OMIO_MT_AR | OMIO_MT_AK);
	cls = (u32)b[4] << 8 | b[5];
	if (cls == OMIO_CLASS_DATA && kind == OMIO_MT_AK && act == OMIO_ACT_MIB_UPLOAD_NEXT) {
		if (ext)                                                /* entries not parsed: all but the first entry's header */
			f = omio_tr_mark(map, c0 + 8u, lim, lim);
		else
			f = omio_tr_values(b, map, (u32)b[8] << 8 | b[9], (u32)b[12] << 8 | b[13], 14u, end, 0, lim);
	} else if (omio_tr_whole(cls) || omio_tr_walked(cls)) {
		u32 vstart, mask;
		if (kind == OMIO_MT_AR && (act == OMIO_ACT_SET || act == 29u)) {          /* Set, Set table: mask, values */
			mask = (u32)b[c0] << 8 | b[c0 + 1u]; vstart = c0 + 2u;
		} else if (kind == 0u && act == 17u) {                                    /* AVC: mask, values */
			mask = (u32)b[c0] << 8 | b[c0 + 1u]; vstart = c0 + 2u;
		} else if (kind == OMIO_MT_AK && act == OMIO_ACT_GET) {                  /* Get response: result, mask, values */
			mask = (u32)b[c0 + 1u] << 8 | b[c0 + 2u]; vstart = c0 + 3u;
			if (!ext) end = c0 + 28u;       /* baseline: 25 value bytes, then the optional / execution masks */
		} else if (kind == OMIO_MT_AR && act == OMIO_ACT_CREATE) {               /* Create: set-by-create values, no mask */
			mask = 0x10000u; vstart = c0;
		} else if (kind == OMIO_MT_AK && act == 26u) {                           /* Get next response: result, values */
			mask = 0x10000u; vstart = c0 + 1u;
		} else if (omio_tr_noval(kind, act)) {
			mask = 0; vstart = end;                                          /* no attribute values in these */
		} else {
			mask = 0x10000u; vstart = c0;                                    /* not understood: fail closed */
		}
		f = omio_tr_values(b, map, cls, mask, vstart, end, ext, lim);
	}
	if (f && !ext) omio_tr_mark(map, 44u, OMIO_TRACE_MSG, lim);                    /* the CRC over the marked bytes */
	return f;
}

/* the rule on the version-2 ring's 48-byte window (b[0..48), zero past n; map NULL or 48 bytes) */
static inline u32 omio_trace_secret_map(const u8 *b, u32 n, u8 *map)
{
	return omio_trace_secret_map_n(b, n, OMIO_TRACE_MSG, map);
}

/* Blank (in place, b[0..48) as for omio_trace_secret_map) every byte the rule marks: what the logger's export shows
 * (omci_trace --mask; the tests' model of it). Returns OMIO_TRF_SECRET when the message carries a credential, else 0.
 * (Until step 3 an out-of-line function of omio.c; inline since: its one caller is the reader's tests.) */
static inline u32 omio_trace_redact(u8 *b, u32 n)
{
	u8 map[OMIO_TRACE_MSG];
	u32 f;
	memset(map, 0, sizeof map);
	f = omio_trace_secret_map(b, n, map);
	for (u32 i = 0; i < OMIO_TRACE_MSG; i++)
		if (map[i]) b[i] = 0;
	return f ? OMIO_TRF_SECRET : 0;
}

#endif
