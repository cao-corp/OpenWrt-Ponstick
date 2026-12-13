/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ngd_ev_test.c — unit tests of ngd_ev.c, the driver-event model (task #452 step 2d, W486). Host x86_64 + ASan/UBSan
 * and MIPS under qemu. Every assertion name starts with "ev:"; the mutation runner (mutate.py, kind "unit") keys on
 * them. */
#include "ngd_ev.h"
#include "ngd.h"
#include "ngd_live.h"                 /* the SLOW ring the Rx-dip rule reads */ /*@ TASKS #878 */
#include "str/str.h"
#include <string.h>

#if defined(__mips__)
#define SAY(fmt, ...) dprintf(2, fmt, ##__VA_ARGS__)
#else
#include <stdio.h>
#define SAY(fmt, ...) fprintf(stderr, fmt, ##__VA_ARGS__)
#endif

static int fails, checks;

static void expect(int cond, const char *name)
{
	checks++;
	if (!cond) {
		fails++;
		SAY("FAIL %s\n", name);
	}
}

static bool has(const char *hay, const char *needle) { return strstr(hay, needle) != NULL; }

static void be32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }

/* an element: header {id, len} + payload */
static u32 el(u8 *b, u32 id, const void *pl, u32 n)
{
	be32(b, id);
	be32(b + 4, n);
	if (n) memcpy(b + 8, pl, n);
	return 8 + n;
}

static u32 ploam_el(u8 *b, u32 dir_id, u8 onu, u8 mid, const u8 content[10])
{
	u8 m[12];
	m[0] = onu;
	m[1] = mid;
	memcpy(m + 2, content, 10);
	return el(b, dir_id, m, 12);
}

static u32 words(u8 *b, u32 id, const u32 *w, u32 n)
{
	u8 p[64];
	for (u32 i = 0; i < n; i++) be32(p + 4 * i, w[i]);
	return el(b, id, p, 4 * n);
}

static char doc[NGD_EV_JSON_CAP * 2];

static const char *render(const struct ngd_ev *m)
{
	strbuf sb;
	sb_init(&sb, doc, sizeof doc);
	ngd_ev_json_body(&sb, m, "t", 7);
	expect(sb_ok(&sb), "ev: document fits the buffer");
	return doc;
}

/* the planted credential bytes may appear in no form: verbatim, hex (either case, with or without separators) or
 * as decimal bytes */
static bool leaks(const char *text, const u8 *b, u32 n)
{
	char f[5][128];
	strbuf s;
	for (u32 k = 0; k < 5; k++) {
		sb_init(&s, f[k], sizeof f[k]);
		for (u32 i = 0; i < n; i++) {
			if (k == 0) sb_putc(&s, (char)b[i]);
			else if (k == 1) sb_printf(&s, "%02x", b[i]);
			else if (k == 2) sb_printf(&s, "%02X", b[i]);
			else if (k == 3) sb_printf(&s, i ? " %02x" : "%02x", b[i]);
			else sb_printf(&s, i ? ",%u" : "%u", b[i]);
		}
		if (has(text, f[k])) return true;
	}
	return false;
}

/*@ d with every ,"credential":{...} object cut out (the one place a credential may be: class secret, TASKS #521) */
static char nocred[NGD_EV_JSON_CAP * 2];
static const char *without_credentials(const char *d)
{
	u32 k = 0;
	const char *needle = ",\"credential\":{";
	u32 nl = strlen(needle);
	for (const char *p = d; *p;) {
		if (!memcmp(p, needle, nl)) {
			p += nl;
			while (*p && *p != '}') p++;       /* the object is flat: its strings are escaped, '}' ends it */
			if (*p) p++;
			continue;
		}
		if (k + 1 < sizeof nocred) nocred[k++] = *p;
		p++;
	}
	nocred[k] = 0;
	return nocred;
}

static void t_mask(void)
{
	u32 m = NGD_ONU_EV_MASK;
	expect(m == 0x0037e1eeu, "ev: mask value 0x37e1ee");
	expect(ngd_onu_fifo_bytes(m) == 0x1000u, "ev: the mask selects the 4 KiB FIFO");
	expect(!(m & ((1u << 0) | (1u << 4) | (1u << 9) | (1u << 10) | (1u << 11) | (1u << 12) | (1u << 19))),
	       "ev: not subscribed: hardware, OMCI rx/tx, SCE, BWMAP, ioctl trace, ToD");
	expect(ngd_onu_fifo_bytes(0x1000u | 0x8000u) == 0x4000u && ngd_onu_fifo_bytes(0x10u | 0x8000u) == 0x2000u &&
	       ngd_onu_fifo_bytes(0x8000u | (1u << 19)) == 0x1000u && ngd_onu_fifo_bytes(1u << 19) == 0x80u &&
	       ngd_onu_fifo_bytes(0x2u) == 0x200u && ngd_onu_fifo_bytes(0) == 0, "ev: FIFO ladder (oracle @0x210e4)");
}

static void t_ploam(void)
{
	static struct ngd_ev m;
	u8 b[256];
	const char *d;
	static const u8 pw[10] = { 'P', 'W', 'C', 'A', 'N', 'A', 'R', 'Y', '4', '2' };
	static const u8 key1[10] = { 0x01, 0x00, 'K', 'E', 'Y', 'C', 'N', 'R', 'Y', '1' };
	static const u8 key2[10] = { 0x01, 0x01, 0xde, 0xad, 0xbe, 0xef, 0x13, 0x57, 0x9b, 0xdf };
	ngd_ev_init(&m);
	/* US Password x3 (the driver sends it three times): one entry, count 3, KEPT and marked secret; the FIFO
	 * element's bytes wiped */ /*@ TASKS #521 */
	for (int i = 0; i < 3; i++) {
		u32 n = ploam_el(b, NGD_ONU_EV_PLOAM_US, 5, 2, pw);
		ngd_ev_onu(&m, 1000 + i, b, n, false);
		bool zero = true;
		for (u32 k = 8; k < n; k++) zero &= b[k] == 0;
		expect(zero, "ev: credential bytes wiped from the element");
	}
	u32 n = ploam_el(b, NGD_ONU_EV_PLOAM_US, 5, 5, key1);
	ngd_ev_onu(&m, 2000, b, n, false);
	expect(b[10] == 0 && b[12] == 0, "ev: key bytes wiped from the element");
	n = ploam_el(b, NGD_ONU_EV_PLOAM_US, 5, 5, key2);
	ngd_ev_onu(&m, 2001, b, n, false);
	d = render(&m);
	expect(m.pl_n == 2 && m.pl[0].count == 3 && m.pl[0].secret && m.pl[0].has_onu && m.pl[0].onu_id == 5 &&
	       m.pl[0].info[0] == 0 && m.pl[0].cred_kind == NGD_CRED_PASSWORD && !memcmp(m.pl[0].cred, pw, 10) &&
	       m.pl[1].count == 2 && m.pl[1].secret && m.pl[1].cred_kind == NGD_CRED_KEY && !memcmp(m.pl[1].cred, key2 + 2, 8),
	       "ev: Password / Encryption_Key entries kept, marked secret (the latest key fragment)");
	expect(has(d, "{\"mono_ms\":1000,\"last_ms\":1002,\"count\":3,\"dir\":\"us\",\"id\":2,\"name\":\"Password\","
		      "\"onu_id\":5,\"secret\":true,\"info\":\"\",\"ident\":null,\"credential\":{\"secret\":true,\"kind\":\"password\","
		      "\"hex\":\"505743414e4152593432\",\"text\":\"PWCANARY42\"}}"), "ev: Password json: the password kept, marked secret");
	expect(has(d, "\"name\":\"Encryption_Key\",\"onu_id\":5,\"secret\":true,\"info\":\"key_index=1 fragment=1\",\"ident\":null,"
		      "\"credential\":{\"secret\":true,\"kind\":\"key\",\"hex\":\"deadbeef13579bdf\",\"text\":"),
	       "ev: Encryption_Key json: the key fragment kept, marked secret");
	{
		const char *rest = without_credentials(d);
		expect(!leaks(rest, pw, 10) && !leaks(rest, key2 + 2, 8) && !leaks(rest, pw + 4, 4) && !has(rest, "CANARY") &&
		       has(rest, "\"name\":\"Password\""), "ev: no credential byte OUTSIDE the credential objects");
	}
	/* a DS message of every type decodes to a name and numbers only */
	ngd_ev_init(&m);
	static const u8 c_uo[10] = { 32, 8, 4, 0xaa, 0xab, 0x59, 0x83, 0x25, 0x01, 0x02 };
	static const u8 c_sn[10] = { 3, 'H', 'W', 'T', 'C', 0x5e, 0xed, 0x1a, 0x2b, 0 };
	static const u8 c_rt[10] = { 0, 0, 0, 0x12, 0x34, 0, 0, 0, 0, 0 };
	static const u8 c_al[10] = { 0x40, 0x10, 1, 0, 0, 0, 0, 0, 0, 0 };   /* Alloc-ID 1025 = 0x401: abcdefgh ijkl0000 */
	static const u8 c_pid[10] = { 0x21, 'P', 'O', 'N', '\\', '7', 0x01, 0, 0x01, 0x2c };
	static const u8 c_dsn[10] = { 0xff, 'A', 'B', 'C', 'D', 1, 2, 3, 4, 0 };
	static const u8 c_port[10] = { 1, 0x12, 0x30, 0, 0, 0, 0, 0, 0, 0 };
	static const u8 c_snu[10] = { 'H', 'W', 'T', 'C', 0x5e, 0xed, 0x1a, 0x2b, 0x12, 0x34 };
	u64 t = 10;
	/* our own serial first (the upstream Serial_Number_ONU): the reference for the downstream ones */
	n = ploam_el(b, NGD_ONU_EV_PLOAM_US, 0xff, 0x01, c_snu); ngd_ev_onu(&m, t++, b, n, false);
	n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 0xff, 0x01, c_uo); ngd_ev_onu(&m, t++, b, n, false);
	n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 0xff, 0x03, c_sn); ngd_ev_onu(&m, t++, b, n, false);
	n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 3, 0x04, c_rt); ngd_ev_onu(&m, t++, b, n, false);
	n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 3, 0x0a, c_al); ngd_ev_onu(&m, t++, b, n, false);
	n = ploam_el(b, NGD_ONU_EV_PLOAM_US, 3, 0x09, (const u8[10]){ 0x0a, 3, 0x0a, 4, 1, 1 }); ngd_ev_onu(&m, t++, b, n, false);
	n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 0xff, 0x15, c_pid); ngd_ev_onu(&m, t++, b, n, false);
	n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 0xff, 0x06, c_dsn); ngd_ev_onu(&m, t++, b, n, false);
	n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 3, 0x0e, c_port); ngd_ev_onu(&m, t++, b, n, false);
	n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 3, 0x2a, c_rt); ngd_ev_onu(&m, t++, b, n, false);
	d = render(&m);
	expect(has(d, "\"name\":\"Upstream_Overhead\",\"onu_id\":255,\"secret\":false,\"info\":\"guard=32 t1=8 t2=4 flags=0x25 preeq=258\",\"ident\":null"),
	       "ev: Upstream_Overhead decoded");
	expect(has(d, "\"name\":\"Assign_ONU-ID\",\"onu_id\":255,\"secret\":false,\"info\":\"assign=3 target=self\",\"ident\":\"HWTC5EED1A2B\""),
	       "ev: Assign_ONU-ID for our own serial: serial in ident");
	expect(has(d, "\"name\":\"Ranging_Time\",\"onu_id\":3,\"secret\":false,\"info\":\"path=0 eqd=4660\""), "ev: Ranging_Time decoded");
	expect(has(d, "\"name\":\"Assign_Alloc-ID\",\"onu_id\":3,\"secret\":false,\"info\":\"alloc=1025 type=1\""), "ev: Assign_Alloc-ID decoded");
	expect(has(d, "\"dir\":\"us\",\"id\":9,\"name\":\"Acknowledge\",\"onu_id\":3,\"secret\":false,\"info\":\"ack=Assign_Alloc-ID\""),
	       "ev: Acknowledge names the acknowledged type only");
	expect(has(d, "\"name\":\"PON-ID\",\"onu_id\":255,\"secret\":false,\"info\":\"type=0x21 tx_power=300\",\"ident\":\"PON\\\\x5c7\\\\x01\""),
	       "ev: PON-ID: text ident escaped");
	expect(has(d, "\"info\":\"ctrl=disable_one target=other neighbour=A\",\"ident\":null"),
	       "ev: Disable_Serial_Number decoded; the other module named by its pseudonym (TASKS #786)");
	expect(!has(d, "ABCD") && !leaks(d, c_dsn + 1, 8), "ev: another ONU's serial is not kept");
	expect(has(d, "\"info\":\"port=291 enable=1\""), "ev: Configure_Port-ID decoded");
	expect(has(d, "\"dir\":\"us\",\"id\":1,\"name\":\"Serial_Number_ONU\",\"onu_id\":255,\"secret\":false,\"info\":\"gem=1 power=0\",\"ident\":\"HWTC5EED1A2B\""),
	       "ev: Serial_Number_ONU: serial in ident");
	expect(has(d, "\"id\":42,\"name\":\"unknown\",\"onu_id\":3,\"secret\":false,\"info\":\"\",\"ident\":null"),
	       "ev: an unknown type keeps no byte");
	expect(has(d, "\"ploam\":[{\"mono_ms\":19,") , "ev: ploam newest first");
	/* before our own serial is known, a downstream serial cannot be told apart: not kept */
	ngd_ev_init(&m);
	n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 0xff, 0x03, c_sn); ngd_ev_onu(&m, 1, b, n, false);
	d = render(&m);
	expect(has(d, "\"info\":\"target=unknown neighbour=A\",\"ident\":null") && !has(d, "HWTC") && !has(d, "assign=3"),
	       "ev: a downstream serial before our own is known is not kept — nor its ONU-ID (TASKS #786)");
	/* other modules are named by pseudonyms — in the order this boot saw them, the same module the same letter,
	 * never an ONU-ID, a maker code or a serial byte; our own Assign_ONU-ID keeps its number and maker */ /*@ TASKS #786 */
	{
		static const u8 own[10] = { 'Z', 'Q', 'T', 'C', 0x11, 0x22, 0x33, 0x44, 0x12, 0x34 };
		static const u8 nb1[8] = { 'N', 'B', 'R', 'X', 0x5a, 0x6b, 0x7c, 0x8d };
		static const u8 nb2[8] = { 'Y', 'W', 'Q', 'V', 0x01, 0x02, 0x03, 0x04 };
		static const u8 key[32] = { 7 };
		ngd_ev_init(&m);
		ngd_nb_init(&m.nb, key);
		u8 c[10] = { 0 };
		t = 500;
		n = ploam_el(b, NGD_ONU_EV_PLOAM_US, 0xff, 0x01, own); ngd_ev_onu(&m, t++, b, n, false);
		c[0] = 41; memcpy(c + 1, nb1, 8); n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 0xff, 0x03, c); ngd_ev_onu(&m, t++, b, n, false);
		c[0] = 42; memcpy(c + 1, nb2, 8); n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 0xff, 0x03, c); ngd_ev_onu(&m, t++, b, n, false);
		c[0] = 7; memcpy(c + 1, own, 8); n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 0xff, 0x03, c); ngd_ev_onu(&m, t++, b, n, false);
		c[0] = 43; memcpy(c + 1, nb1, 8); n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 0xff, 0x03, c); ngd_ev_onu(&m, t++, b, n, false);
		c[0] = 0x00; memcpy(c + 1, nb2, 8); n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 0xff, 0x06, c); ngd_ev_onu(&m, t++, b, n, false);
		d = render(&m);
		expect(m.pl_n == 6 && str_eq(m.pl[1].info, "target=other neighbour=A") && str_eq(m.pl[2].info, "target=other neighbour=B") &&
		       str_eq(m.pl[3].info, "assign=7 target=self") && str_eq(m.pl[4].info, "target=other neighbour=A") &&
		       str_eq(m.pl[5].info, "ctrl=enable_one target=other neighbour=B") && m.nb.n == 2,
		       "ev: neighbours named in the order seen, the same module the same letter across message types (TASKS #786)");
		expect(m.pl[3].has_maker && !memcmp(m.pl[3].maker, "ZQTC", 4) && m.pl[1].has_maker && !memcmp(m.pl[1].maker, "NBRX", 4) &&
		       m.pl[2].has_maker && !memcmp(m.pl[2].maker, "YWQV", 4) && m.pl[5].has_maker && !memcmp(m.pl[5].maker, "YWQV", 4),
		       "ev: every entry keeps its serial's maker code, ours and a neighbour's (D40: diagnostic)");
		expect(!has(d, "assign=41") && !has(d, "assign=42") && !has(d, "assign=43") && !leaks(d, nb1 + 4, 4) && !leaks(d, nb2 + 4, 4),
		       "ev: no neighbour ONU-ID or serial byte in the document");
		/* the same key, a fresh table (a daemon restarted without its file): the same order gives the same letters; another
		 * key keeps the order too (letters are positions, the key only hides the table's tags) */
		struct ngd_nb t1, t2;
		static const u8 nbkey2[32] = { 9 };
		char a[8], bb[8];
		ngd_nb_init(&t1, key); ngd_nb_init(&t2, nbkey2);
		ngd_nb_name(&t1, nb2, a); ngd_nb_name(&t2, nb2, bb);
		expect(str_eq(a, "A") && str_eq(bb, "A") && t1.tag[0] != t2.tag[0] && ngd_nb_valid(&t1),
		       "ev: a pseudonym is a position; the stored tag depends on the boot's key");
		/* past 26: two letters; past the table: "more" (a fresh table) */
		ngd_nb_init(&t1, key);
		for (u32 i = 0; i < NGD_NB_N + 2u; i++) {
			u8 sn[8] = { 'Q', 'Q', 'Q', 'Q', (u8)(i >> 8), (u8)i, 0x55, 0xaa };
			ngd_nb_name(&t1, sn, a);
			if (i == 25u) expect(str_eq(a, "Z"), "ev: the 26th neighbour is Z");
			if (i == 26u) expect(str_eq(a, "AA"), "ev: the 27th neighbour is AA");
			if (i == NGD_NB_N - 1u) expect(str_eq(a, "DX"), "ev: the table's last neighbour is DX");
			if (i == NGD_NB_N) expect(str_eq(a, NGD_NB_MORE) && t1.n == NGD_NB_N, "ev: past the table, \"more\" (the table stays bounded)");
		}
		t1.n = NGD_NB_N + 1u;
		expect(!ngd_nb_valid(&t1), "ev: a table read back with a count past its cap is refused");
	}
	/* a run of the same type is one entry with the latest decode */
	ngd_ev_init(&m);
	for (u32 i = 0; i < 10; i++) {
		u8 c[10] = { 0, 0, 0, (u8)i, (u8)i, 0, 0, 0, 0, 0 };
		n = ploam_el(b, NGD_ONU_EV_PLOAM_US, 3, 0x08, c);
		ngd_ev_onu(&m, 100 + i, b, n, false);
	}
	expect(m.pl_n == 1 && m.pl[0].count == 10 && m.pl[0].t_ms == 100 && m.pl[0].last_ms == 109 &&
	       str_eq(m.pl[0].info, "errors=9 seq=9"), "ev: consecutive REI coalesced");
	/* the second tester's OLT (r596): a registration, then Upstream_Overhead + Extended_Burst_Length + REI every 5 s for
	 * 20 min — the registration must stay in the ring, the chatter must take ONE entry per type */
	ngd_ev_init(&m);
	static const u8 reg_ids[] = { 0x03, 0x04, 0x09, 0x0a, 0x12, 0x08, 0x0e };  /* Assign_ONU-ID … Encrypted_Port-ID (DS) */
	for (u32 i = 0; i < sizeof reg_ids; i++) {
		u8 c[10] = { 13, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
		n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 13, reg_ids[i], c); ngd_ev_onu(&m, 1000 + i, b, n, false);
	}
	for (u32 i = 0; i < 240; i++) {
		u8 uo[10] = { 32, 0, 0, 0, 0, 0, 0, 0x20, 0, 0 }, ebl[10] = { 120, 120, 0, 0, 0, 0, 0, 0, 0, 0 };
		u8 rei[10] = { 0, 0, 0, (u8)i, (u8)(i & 15), 0, 0, 0, 0, 0 };
		n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 0xff, 0x01, uo); ngd_ev_onu(&m, 2000 + 5000 * i, b, n, false);
		n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 0xff, 0x14, ebl); ngd_ev_onu(&m, 2001 + 5000 * i, b, n, false);
		n = ploam_el(b, NGD_ONU_EV_PLOAM_US, 13, 0x08, rei); ngd_ev_onu(&m, 2002 + 5000 * i, b, n, false);
	}
	d = render(&m);
	expect(m.pl_n == sizeof reg_ids + 3 && has(d, "\"name\":\"Assign_ONU-ID\"") && has(d, "\"name\":\"Ranging_Time\"") &&
	       m.pl[sizeof reg_ids].count == 240 && m.pl[sizeof reg_ids + 1].count == 240 && m.pl[sizeof reg_ids + 2].count == 240 &&
	       m.pl[sizeof reg_ids].t_ms == 2000 && m.pl[sizeof reg_ids].last_ms == 2000 + 5000 * 239,
	       "ev: interleaved periodic chatter (Upstream_Overhead, Extended_Burst_Length, REI) = one entry each; the registration kept");
	/* a CHANGED Upstream_Overhead (another guard) is an event: a new entry */
	{
		u8 uo2[10] = { 64, 0, 0, 0, 0, 0, 0, 0x20, 0, 0 };
		n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 0xff, 0x01, uo2); ngd_ev_onu(&m, 3000000, b, n, false);
	}
	expect(m.pl_n == sizeof reg_ids + 4 && strstr(m.pl[(m.pl_n - 1u) % NGD_EV_PL_N].info, "guard=64") != NULL,
	       "ev: an Upstream_Overhead with another decode is a new entry");
}

static void t_state_alarm_link(void)
{
	static struct ngd_ev m;
	u8 b[128];
	u32 n;
	const char *d;
	ngd_ev_init(&m);
	ngd_ev_seed_state(&m, 5, 1, 0, 77);
	for (u32 s = 2; s <= 5; s++) {
		n = words(b, NGD_ONU_EV_STATE, (const u32[]){ s, s - 1, 100 * s }, 3);
		ngd_ev_onu(&m, 10 * s, b, n, false);
	}
	d = render(&m);
	expect(has(d, "\"timeline\":[{\"mono_ms\":50,\"state\":5,\"previous\":4,\"elapsed_ms\":500,\"source\":\"event\","
		      "\"driver_ms\":500,\"driver_mono_ms\":null},{\"mono_ms\":40,\"state\":4,"), "ev: timeline newest first");
	expect(has(d, "{\"mono_ms\":5,\"state\":1,\"previous\":0,\"elapsed_ms\":77,\"source\":\"initial\",\"driver_ms\":77,"
		      "\"driver_mono_ms\":null}]"), "ev: timeline seeded from the state getter");
	expect(has(d, "\"ploam_state\":{\"current\":5,\"previous\":4,\"since_ms\":50}"), "ev: ploam_state = newest");
	n = words(b, NGD_ONU_EV_ALARM, (const u32[]){ 1, 1 }, 2); ngd_ev_onu(&m, 60, b, n, false);
	n = words(b, NGD_ONU_EV_ALARM, (const u32[]){ 0, 0 }, 2); ngd_ev_onu(&m, 61, b, n, false);
	n = el(b, NGD_OPT_EV_ALARM, (const u8[]){ 0, 0, 0, 12, 0, 0, 0, 1 }, 8); ngd_ev_optic(&m, 62, b, n);
	n = el(b, NGD_OPT_EV_TX_FAULT, (const u8[]){ 0, 0, 0, 1 }, 4); ngd_ev_optic(&m, 63, b, n);
	n = el(b, NGD_OPT_EV_TX_DISABLE, (const u8[]){ 0, 0, 0, 0 }, 4); ngd_ev_optic(&m, 64, b, n);
	n = el(b, NGD_OPT_EV_STATE, (const u8[]){ 0, 0, 0, 9 }, 4); ngd_ev_optic(&m, 65, b, n);
	n = el(b, NGD_OPT_EV_TIMESTAMP, (const u8[]){ 0, 0, 0x30, 0x39 }, 4); ngd_ev_optic(&m, 66, b, n);
	/*@ link: {port, old, new, speed, duplex} — speed is word 3, duplex word 4 (the oracle's order, W222) */
	n = words(b, NGD_ONU_EV_LINK, (const u32[]){ 0, 0, 1, 4, 2 }, 5); ngd_ev_onu(&m, 70, b, n, false);
	n = words(b, NGD_ONU_EV_LAN_PORT_INIT, (const u32[]){ 2, 1 }, 2); ngd_ev_onu(&m, 71, b, n, false);
	n = el(b, NGD_ONU_EV_LOOP, (const u8[]){ 3 }, 1); ngd_ev_onu(&m, 72, b, n, false);
	n = el(b, NGD_ONU_EV_LAN_TCA, (const u8[]){ 1 }, 1); ngd_ev_onu(&m, 73, b, n, false);
	n = el(b, NGD_ONU_EV_GPE_TCA, (const u8[]){ 0x01, 0x07 }, 2); ngd_ev_onu(&m, 74, b, n, false);
	n = el(b, NGD_ONU_EV_BRIDGE_TCA, (const u8[]){ 0, 3 }, 2); ngd_ev_onu(&m, 75, b, n, false);
	n = el(b, NGD_ONU_EV_BRIDGE_PORT_TCA, (const u8[]){ 0, 9 }, 2); ngd_ev_onu(&m, 76, b, n, false);
	n = el(b, NGD_ONU_EV_GTC_TCA, NULL, 0); ngd_ev_onu(&m, 77, b, n, false);
	n = el(b, NGD_ONU_EV_15MIN, NULL, 0); ngd_ev_onu(&m, 78, b, n, false);
	n = words(b, NGD_ONU_EV_GTC_STATUS, (const u32[]){ 1, 0, 2, 0, 3, 1, 1, 3, 17, 35000, 1 }, 11);
	ngd_ev_onu(&m, 79, b, n, false);
	n = el(b, NGD_ONU_EV_EXCEPTION, NULL, 0); ngd_ev_onu(&m, 80, b, n, false);
	d = render(&m);
	expect(has(d, "\"alarms\":[{\"mono_ms\":64,\"source\":\"optic\",\"kind\":\"tx_disable_pin\",\"code\":7,\"name\":\"tx_disable_pin\",\"set\":false},"
		      "{\"mono_ms\":63,\"source\":\"optic\",\"kind\":\"tx_fault\",\"code\":8,\"name\":\"tx_fault\",\"set\":true},"
		      "{\"mono_ms\":62,\"source\":\"optic\",\"kind\":\"alarm\",\"code\":12,\"name\":\"loss_of_signal\",\"set\":true},"
		      "{\"mono_ms\":61,\"source\":\"onu\",\"kind\":\"alarm\",\"code\":0,\"name\":\"signal_degrade\",\"set\":false},"
		      "{\"mono_ms\":60,\"source\":\"onu\",\"kind\":\"alarm\",\"code\":1,\"name\":\"signal_fail\",\"set\":true}]"),
	       "ev: alarms ONU + optic, newest first");
	expect(has(d, "{\"mono_ms\":70,\"kind\":\"link\",\"port\":0,\"index\":null,\"old\":0,\"new\":1,\"speed\":4,\"duplex\":2}"),
	       "ev: link speed/duplex from words 3/4");
	expect(has(d, "{\"mono_ms\":71,\"kind\":\"lan_port_init\",\"port\":2,\"index\":null,\"old\":null,\"new\":1,\"speed\":null,\"duplex\":null}") &&
	       has(d, "\"kind\":\"loop_detect\",\"port\":3,") && has(d, "\"kind\":\"lan_tca\",\"port\":1,") &&
	       has(d, "\"kind\":\"gpe_tca\",\"port\":null,\"index\":263,") && has(d, "\"kind\":\"bridge_tca\",\"port\":null,\"index\":3,") &&
	       has(d, "\"kind\":\"bridge_port_tca\",\"port\":null,\"index\":9,") && has(d, "\"kind\":\"gtc_tca\",") &&
	       has(d, "\"kind\":\"interval_end\","), "ev: LAN port / loop / TCA / interval entries");
	expect(has(d, "\"gtc\":{\"mono_ms\":79,\"ds_fec\":true,\"us_fec\":false,\"ploam_waiting\":2,\"ploam_overflow\":0,"
		      "\"ds_state\":3,\"ds_sf_state\":1,\"pee\":true,\"onu_id\":3,\"ds_delay\":17,\"response_time\":35000,\"start_offset\":true}") &&
	       has(d, "\"kind\":\"gtc_status\",\"port\":null,\"index\":null,\"old\":null,\"new\":1,"), "ev: GTC status decoded");
	expect(has(d, "\"state\":9,\"state_name\":\"run\",\"state_ms\":65,\"laser_age_s\":12345,\"tx_fault\":true,\"tx_disable_pin\":0"),
	       "ev: optic scalars");
	expect(m.onu.by_id[NGD_ONU_EV_EXCEPTION] == 1 && m.onu.malformed == 0 && m.onu.unknown == 0, "ev: exception counted only");
}

static void t_bad(void)
{
	static struct ngd_ev m;
	u8 b[64];
	u32 n;
	ngd_ev_init(&m);
	ngd_ev_onu(&m, 1, b, 4, false);                                           /* shorter than a header */
	n = el(b, NGD_ONU_EV_STATE, (const u8[12]){ 0 }, 12); be32(b + 4, 13);      /* header length disagrees */
	ngd_ev_onu(&m, 2, b, n, false);
	n = el(b, NGD_ONU_EV_PLOAM_DS, (const u8[11]){ 0 }, 11); ngd_ev_onu(&m, 3, b, n, false);   /* 11-byte PLOAM */
	n = el(b, NGD_ONU_EV_LINK, (const u8[12]){ 0 }, 12); ngd_ev_onu(&m, 4, b, n, false);       /* 3-word link */
	n = el(b, 30, NULL, 0); ngd_ev_onu(&m, 5, b, n, false);                                   /* no such id */
	n = el(b, NGD_ONU_EV_OMCI_RX, (const u8[4]){ 0 }, 4); ngd_ev_onu(&m, 6, b, n, false);    /* not subscribed */
	n = el(b, NGD_ONU_EV_TOD, (const u8[4]){ 0 }, 4); ngd_ev_onu(&m, 7, b, n, false);
	expect(m.onu.events == 7 && m.onu.malformed == 4 && m.onu.unknown == 3, "ev: malformed / unknown ONU elements counted");
	expect(m.tl_n == 0 && m.pl_n == 0 && m.lk_n == 0 && m.al_n == 0, "ev: a bad element records nothing");
	ngd_ev_optic(&m, 8, b, 7);
	n = el(b, NGD_OPT_EV_ALARM, (const u8[4]){ 0 }, 4); ngd_ev_optic(&m, 9, b, n);
	n = el(b, 6, (const u8[4]){ 0 }, 4); ngd_ev_optic(&m, 10, b, n);
	n = el(b, 99, NULL, 0); ngd_ev_optic(&m, 11, b, n);
	expect(m.opt.events == 4 && m.opt.malformed == 2 && m.opt.unknown == 2 && m.al_n == 0,
	       "ev: malformed / unknown optic elements counted");
	/* the overflow flag: episodes = rising edges, reads = every flagged read */
	static const bool fl[] = { false, true, true, false, true, false };
	n = el(b, NGD_ONU_EV_15MIN, NULL, 0);
	for (u32 i = 0; i < ARRAY_LEN(fl); i++) ngd_ev_onu(&m, 20 + i, b, n, fl[i]);
	expect(m.onu.overflows == 2 && m.onu.overflow_reads == 3, "ev: overflow episodes counted");
	const char *d = render(&m);
	expect(has(d, "\"overflows\":2,\"overflow_reads\":3"), "ev: overflow published");
}

static void t_rings(void)
{
	static struct ngd_ev m;
	u8 b[64];
	u32 n;
	ngd_ev_init(&m);
	for (u32 i = 0; i < 100; i++) {
		n = words(b, NGD_ONU_EV_STATE, (const u32[]){ i, i + 1, i }, 3);
		ngd_ev_onu(&m, i, b, n, false);
		n = words(b, NGD_ONU_EV_ALARM, (const u32[]){ i & 1, 1 }, 2);
		ngd_ev_onu(&m, i, b, n, false);
	}
	const char *d = render(&m);
	expect(has(d, "\"timeline\":[{\"mono_ms\":99,\"state\":99,") && has(d, "{\"mono_ms\":68,\"state\":68,") &&
	       !has(d, "\"mono_ms\":67,\"state\":67,"), "ev: timeline keeps the newest 32");
	expect(has(d, "\"lost\":{\"timeline\":68,\"ploam\":0,\"alarms\":68,\"link\":0,\"optic_states\":0,\"ploam_kept\":0,\"gaps\":0,\"rx_dips\":0}"), "ev: lost counts");
	/* alternating DS/US PLOAM: no coalescing, the ring holds 48 */
	ngd_ev_init(&m);
	for (u32 i = 0; i < 60; i++) {
		n = ploam_el(b, (i & 1) ? NGD_ONU_EV_PLOAM_US : NGD_ONU_EV_PLOAM_DS, 3, (i & 1) ? 9 : 10, (const u8[10]){ 0 });
		ngd_ev_onu(&m, i, b, n, false);
	}
	u32 cnt = 0;
	for (const char *p = render(&m); (p = strstr(p, "\"last_ms\":")) != NULL; p++) cnt++;
	expect(m.pl_n == 60 && cnt == NGD_EV_PL_N && has(doc, "\"lost\":{\"timeline\":0,\"ploam\":12,") &&
	       has(doc, "\"ploam_kept\":[]") && m.plk_n == 0, "ev: ploam ring bound 48 (no state change: nothing kept)");
	/* servo ticks: the first one is a change (servo_active), the rest are not; 5 s without one clears it */
	ngd_ev_init(&m);
	m.opt.subscribed = true;
	n = el(b, NGD_OPT_EV_SERVO, NULL, 0);
	expect(ngd_ev_optic(&m, 1000, b, n) && m.servo_active, "ev: first servo tick = active");
	m.dirty = false;
	for (u32 i = 1; i <= 50; i++) ngd_ev_optic(&m, 1000 + 55 * i, b, n);
	expect(!m.dirty && m.servo_ticks == 51, "ev: servo ticks alone change nothing");
	expect(!ngd_ev_tick(&m, 4000) && ngd_ev_tick(&m, 1000 + 55 * 50 + 5000) && !m.servo_active, "ev: servo_active clears");
}

/* the gaps — one open window per device, a stall inside an open window is part of it, a closed window
 * rendered with both ends, an open one with to_ms null, the ring bound counted in lost.gaps */ /*@ W1288 (TASKS #702) */
static void t_gaps(void)
{
	static struct ngd_ev m;
	ngd_ev_init(&m);
	m.dirty = false;
	ngd_ev_gap_open(&m, 0, NGD_GAP_OVERFLOW, 1000);
	expect(m.dirty && m.gap_n == 1, "gaps: an overflow opens the ONU's window");
	ngd_ev_gap_open(&m, 0, NGD_GAP_UNSUBSCRIBED, 1500);          /* the cap's dev_down inside the overflow's window */
	ngd_ev_gap_add(&m, 0, NGD_GAP_STALL, 1200, 1300);            /* a stall inside it */
	expect(m.gap_n == 1, "gaps: a failure or a stall inside an open window is part of it (no second entry)");
	ngd_ev_gap_add(&m, 1, NGD_GAP_STALL, 1200, 1300);            /* the optic handle's own stall */
	ngd_ev_gap_close(&m, 0, 4000);
	ngd_ev_gap_close(&m, 1, 9000);                               /* nothing open on the optic: nothing */
	const char *d = render(&m);
	expect(has(d, "\"gaps\":[{\"device\":\"optic\",\"cause\":\"stall\",\"from_ms\":1200,\"to_ms\":1300},"
		   "{\"device\":\"onu\",\"cause\":\"overflow\",\"from_ms\":1000,\"to_ms\":4000}]"),
	       "gaps: rendered newest first, the overflow closed at its re-enable, the optic stall whole");
	ngd_ev_gap_open(&m, 1, NGD_GAP_UNSUBSCRIBED, 5000);
	d = render(&m);
	expect(has(d, "{\"device\":\"optic\",\"cause\":\"unsubscribed\",\"from_ms\":5000,\"to_ms\":null}"),
	       "gaps: an open window has to_ms null (the device is not read now)");
	ngd_ev_gap_close(&m, 1, 4000);                                /* an end before the start is held at the start */
	d = render(&m);
	expect(has(d, "\"cause\":\"unsubscribed\",\"from_ms\":5000,\"to_ms\":5000}"), "gaps: a window never ends before it began");
	for (u32 i = 0; i < 10; i++) ngd_ev_gap_add(&m, 1, NGD_GAP_STALL, 10000 + i, 10000 + i);
	d = render(&m);
	expect(m.gap_n == 13 && has(d, "\"ploam_kept\":0,\"gaps\":5,\"rx_dips\":0}") && !has(d, "\"from_ms\":1000,"),
	       "gaps: the newest 8 kept, the rest counted in lost.gaps");
}

/* the largest document: every ring full, every number at its maximum, every escapable byte escaped */
static void t_size(void)
{
	static struct ngd_ev m;
	strbuf sb;
	memset(&m, 0, sizeof m);
	m.onu.subscribed = m.opt.subscribed = true;
	m.onu.has_error = m.opt.has_error = true;
	m.onu.error = m.opt.error = (s32)0x80000000;
	m.onu.since_ms = m.opt.since_ms = ~(u64)0;
	m.onu.mask = 0xffffffffu;
	m.onu.events = m.onu.malformed = m.onu.unknown = m.onu.overflows = m.onu.overflow_reads = 0xffffffffu;
	m.opt.events = m.opt.malformed = m.opt.unknown = 0xffffffffu;
	for (u32 i = 0; i < NGD_ONU_EV_IDS; i++) m.onu.by_id[i] = m.opt.by_id[i] = 0xffffffffu;
	m.servo_ticks = m.laser_age_s = m.tx_disable = m.opt_state = 0xffffffffu;
	m.has_opt_state = m.has_laser_age = m.has_tx_fault = m.has_tx_disable = m.servo_active = true;
	m.opt_state_ms = ~(u64)0;
	m.has_opt_mode = m.has_loop_mode = m.has_pins = m.has_seed = true;   /*@ W629's fields at their longest */
	m.opt_mode = m.loop_mode = m.pin_tx_disable = m.pin_tx_fault = 0xffffffffu;
	m.seed_ms = ~(u64)0;
	m.seed_err = (s32)0x80000000;
	m.guard_running = m.ovf_blocked = true;
	m.guard_starts = m.suspends = m.ovf_trips = 0xffffffffu;
	m.suspended_ms = ~(u64)0;
	m.gtc.valid = true;
	m.gtc.t_ms = ~(u64)0;
	for (u32 i = 0; i < 11; i++) m.gtc.w[i] = 0xffffffffu;
	/* driver_mono_ms at its longest: a stamp 1 ms before a read at mono 2^64-1 (20 digits) */
	for (u32 i = 0; i < NGD_EV_TL_N; i++)
		m.tl[i] = (struct ngd_ev_tl){ ~(u64)0, 0xffffffffu, 0xffffffffu, 0xffffffffu - NGD_DRV_MS_SKEW - 1u, 1, { 0 }, 0xffffffffu };
	for (u32 i = 0; i < NGD_EV_PL_N; i++) {
		struct ngd_ev_pl *e = &m.pl[i];
		e->t_ms = e->last_ms = ~(u64)0;
		e->count = 0xffffffffu;
		e->dir = NGD_DIR_DS;
		e->id = 0x0e;                                  /* "Configure_Port-ID": a long name */
		e->onu_id = 255;
		e->has_onu = 1;
		e->ident_kind = NGD_IDENT_TEXT;
		e->ident_len = NGD_EV_IDENT;
		memset(e->ident, '\\', NGD_EV_IDENT);       /* each -> "\x5c" -> JSON "\\x5c" */
		memset(e->info, '"', NGD_EV_INFO - 1);       /* each -> \" */
	}
	for (u32 i = 0; i < NGD_EV_AL_N; i++) m.al[i] = (struct ngd_ev_al){ ~(u64)0, 0xffffffffu, NGD_AL_OPTIC, NGD_ALK_TX_DISABLE, 1, 0 };
	for (u32 i = 0; i < NGD_EV_LK_N; i++)
		m.lk[i] = (struct ngd_ev_lk){ ~(u64)0, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
					      0xffffffffu, NGD_LK_BRIDGE_PORT_TCA, 0x1f, { 0 } };
	for (u32 i = 0; i < NGD_EV_OS_N; i++) m.os[i] = (struct ngd_ev_os){ ~(u64)0, 10 };
	/* every gap at its longest ("optic", "unsubscribed", both times 20 digits) */ /*@ W1288 */
	for (u32 i = 0; i < NGD_EV_GAP_N; i++) m.gap[i] = (struct ngd_ev_gap){ ~(u64)0, ~(u64)0, 1, NGD_GAP_UNSUBSCRIBED, 0, 0 };
	for (u32 i = 0; i < NGD_DIP_N; i++) m.dip[i] = (struct ngd_ev_dip){ ~(u64)0, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0 };
	m.tl_n = m.pl_n = m.al_n = m.lk_n = m.os_n = m.plk_n = m.gap_n = m.dip_n = 0xffffffffu;
	/* every PLOAM entry at its longest, in either form: a decode (above), or a credential */ /*@ TASKS #521 */
	for (u32 form = 0; form < 2; form++) {
		if (form)
			for (u32 i = 0; i < NGD_EV_PL_N; i++) {
				struct ngd_ev_pl *e = &m.pl[i];
				e->dir = NGD_DIR_US;
				e->id = 0x05;                  /* "Encryption_Key" (longer than "Password") */
				e->secret = 1;
				e->cred_kind = NGD_CRED_PASSWORD;   /* "password": the longer kind name */
				e->cred_len = NGD_EV_CRED;
				memset(e->cred, '\\', NGD_EV_CRED);   /* each -> "\x5c" -> JSON "\\x5c" */
			}
		for (u32 i = 0; i < NGD_EV_PLK_N; i++) m.plk[i] = m.pl[i];   /*@ #538 b: the kept ring full of the same */
		sb_init(&sb, doc, sizeof doc);              /* measured in a larger buffer, then held to the cap */
		ngd_ev_json_body(&sb, &m, "omci-utils-ng omci_ngd 99.99", 0x7fffffff);
		omng_env_close(&sb, 0xffffffffu, 0xffffffffu);
		expect(sb_ok(&sb) && sb.len <= NGD_EV_JSON_CAP, form ? "ev: the maximal events.json (credential entries) fits "
		       "NGD_EV_JSON_CAP" : "ev: the maximal events.json fits NGD_EV_JSON_CAP");
		SAY("ngd_ev_test: maximal events.json (%s) %u bytes (cap %u)\n", form ? "credential entries" : "decoded entries",
		    sb.len, NGD_EV_JSON_CAP);
	}
}

/* the Rx-dip rule on a synthetic SLOW ring — one sample a minute, columns rx_nw and pon.state */ /*@ TASKS #878 (W1460 H2) */
#define DIP_CAP NGD_LIVE_SLOW_CAP
static u64 dip_t[DIP_CAP];
static s32 dip_v[DIP_CAP * 2];
static struct ngd_live_ring dip_r;
static u64 dip_now;
static void dip_reset(void)
{
	memset(&dip_r, 0, sizeof dip_r);
	dip_r.cap = DIP_CAP;
	dip_r.t = dip_t;
	dip_r.v = dip_v;
	dip_r.ncol = 2;
	dip_r.col[0] = 0;
	dip_r.col[1] = 1;
	dip_now = 0;
}
/* one minute sample; returns whether the rule recorded a dip after it */
static bool dip_min(struct ngd_ev *m, s32 rx, s32 st)
{
	s32 v[NGD_LIVE_MAX];
	memset(v, 0, sizeof v);
	v[0] = rx;
	v[1] = st;
	dip_now += 60000u;
	ngd_live_push(&dip_r, dip_now, v);
	return ngd_ev_rx_dip(m, &dip_r, 0, 1);
}
static void t_rx_dip(void)
{
	static struct ngd_ev m;
	bool any;
	/* (a) a steady line, then a dip of 3 dB (50 %): ONE entry with the reading and the mean */
	ngd_ev_init(&m);
	dip_reset();
	any = false;
	for (u32 i = 0; i < 120; i++) any |= dip_min(&m, 10000, 5);
	expect(!any && m.dip_n == 0, "ev: dip: a steady line records nothing");
	m.dirty = false;
	expect(dip_min(&m, 5000, 5) && m.dip_n == 1 && m.dirty, "ev: dip: 3 dB under the mean is recorded");
	expect(m.dip[0].rx_nw == 5000 && m.dip[0].mean_nw == 10000 && m.dip[0].samples == 120 && m.dip[0].t_ms == dip_now,
	       "ev: dip: the entry holds the reading, the mean, the samples and the sample's time");
	{
		const char *d = render(&m);
		expect(has(d, "\"rx_dips\":[{\"mono_ms\":7260000,\"rx_nw\":5000,\"mean_nw\":10000,\"samples\":120}]") &&
		       has(d, "\"rx_dips\":0}"), "ev: dip: events.json rx_dips[] and lost.rx_dips");
	}
	/* (b) the same dip again within the hour: nothing; still dipped an hour after the first: the second entry */
	any = false;
	for (u32 i = 0; i < 58; i++) any |= dip_min(&m, 5000, 5);
	expect(!any && m.dip_n == 1, "ev: dip: at most one entry an hour");
	expect(!dip_min(&m, 5000, 5) && dip_min(&m, 5000, 5) && m.dip_n == 2 && m.dip[1].t_ms - m.dip[0].t_ms == NGD_DIP_GAP_MS,
	       "ev: dip: the next entry exactly an hour after the first");
	/* (c) 1.4 dB under (72.4 %) is no dip; the threshold itself (70.79 %) neither; just under it is */
	ngd_ev_init(&m);
	dip_reset();
	for (u32 i = 0; i < 60; i++) (void)dip_min(&m, 100000, 5);
	expect(!dip_min(&m, 72400, 5), "ev: dip: 1.4 dB under is not a dip");
	ngd_ev_init(&m);
	dip_reset();
	for (u32 i = 0; i < 60; i++) (void)dip_min(&m, 100000, 5);
	expect(!dip_min(&m, 70790, 5), "ev: dip: exactly the 1.5 dB threshold (7079/10000) is not a dip");
	ngd_ev_init(&m);
	dip_reset();
	for (u32 i = 0; i < 60; i++) (void)dip_min(&m, 100000, 5);
	expect(dip_min(&m, 70780, 5), "ev: dip: just under the threshold is a dip");
	/* (d) a slow drift: 2 dB down over 24 h, linear in nW per minute toward 63 % — never fires (the mean follows it) */
	ngd_ev_init(&m);
	dip_reset();
	any = false;
	for (u32 i = 0; i < 1440 + 600; i++) {
		u32 k = i < 1440 ? i : 1440;
		any |= dip_min(&m, (s32)(100000 - (37000ull * k) / 1440u), 5);
	}
	expect(!any && m.dip_n == 0, "ev: dip: a slow drift of 2 dB over 24 h records nothing");
	/* (e) too short a history: 29 in-service minutes are no mean */
	ngd_ev_init(&m);
	dip_reset();
	for (u32 i = 0; i < 29; i++) (void)dip_min(&m, 10000, 5);
	expect(!dip_min(&m, 1000, 5), "ev: dip: fewer than 30 samples in the mean judge nothing");
	expect(dip_min(&m, 1000, 5), "ev: dip: the 30th sample makes a mean");
	/* (f) samples outside O5: an outage's dark minutes are not in the mean, and the minutes right after the light returns
	 * are neither judged nor averaged */
	ngd_ev_init(&m);
	dip_reset();
	for (u32 i = 0; i < 40; i++) (void)dip_min(&m, 10000, 5);
	any = false;
	for (u32 i = 0; i < 300; i++) any |= dip_min(&m, i & 1 ? 0 : 5, i & 1 ? 1 : 2);   /* dark / ranging, never O5 */
	any |= dip_min(&m, NGD_LIVE_NULL, 5);                                            /* a failed read in O5 */
	expect(!any, "ev: dip: nothing is judged outside O5");
	expect(!dip_min(&m, 5000, 5) && !dip_min(&m, 5000, 5), "ev: dip: the minutes right after the light returns are not judged");
	expect(dip_min(&m, 5000, 5) && m.dip[0].mean_nw == 10000 && m.dip[0].samples == 40,
	       "ev: dip: after the settle time it is judged against the in-service minutes only");
	/* (g) a long outage's dark minutes would have dragged the mean: the mean of the lit minutes still sees a later dip */
	ngd_ev_init(&m);
	dip_reset();
	for (u32 i = 0; i < 60; i++) (void)dip_min(&m, 10000, 5);
	for (u32 i = 0; i < 600; i++) (void)dip_min(&m, 1, 1);
	for (u32 i = 0; i < 60; i++) (void)dip_min(&m, 10000, 5);
	expect(dip_min(&m, 6000, 5) && m.dip[0].mean_nw == 10000 && m.dip[0].samples == 60 + 58,
	       "ev: dip: the mean holds the settled in-service minutes on both sides of an outage");
	/* (h) no columns: nothing */
	expect(!ngd_ev_rx_dip(&m, &dip_r, 2, 1) && !ngd_ev_rx_dip(&m, NULL, 0, 1), "ev: dip: an absent column judges nothing");
}

/*@ TASKS #538 c (W649): the driver's PLOAM-state clock is jiffies x 4 ms, which Linux starts at -300 s */
static void t_driver_clock(void)
{
	u64 o = 0;
	/*@ r605 on the household fibre (DATA, port_scoping/tester_logs/2026-10-03_r605_pedro-live/ANALYSIS.md): the O4->O5 entry
	 * read at mono 51623 carried 4294718916, the O4->O5 after the drop read at mono 2181124 carried 1881100 */
	expect(ngd_ev_driver_mono(4294718916u, 51623, &o) && o == 51620 && ngd_ev_driver_mono(1881100u, 2181124, &o) && o == 2181100,
	       "ev: driver clock: r605's two O5 entries land 3 / 24 ms before their reads");
	expect(ngd_ev_driver_mono(700005u, 1000000, &o) && o == 1000000, "ev: driver clock: a stamp a tick after the read is the read");
	expect(!ngd_ev_driver_mono(705000u, 1000000, &o), "ev: driver clock: a stamp 5 s after the read is not this kernel's clock");
	expect(!ngd_ev_driver_mono(0u, 100, &o) && !ngd_ev_driver_mono(500u, 50, &o), "ev: driver clock: a stamp before boot is null");
	expect(!ngd_ev_driver_mono((u32)(3000000000ull - NGD_DRV_MS_SKEW - 0x80000001ull), 3000000000ull, &o) &&
	       ngd_ev_driver_mono((u32)(3000000000ull - NGD_DRV_MS_SKEW - 0x7fffffffull), 3000000000ull, &o) &&
	       o == 3000000000ull - 0x7fffffffull, "ev: driver clock: 2^31 ms or more back is ambiguous (null)");
	expect(ngd_ev_driver_mono((u32)(0x100001388ull - NGD_DRV_MS_SKEW - 7u), 0x100001388ull, &o) && o == 0x100001388ull - 7u,
	       "ev: driver clock: across the 2^32 ms wrap (49.7 days)");
	static struct ngd_ev m;
	u8 b[64];
	ngd_ev_init(&m);
	u32 n = words(b, NGD_ONU_EV_STATE, (const u32[]){ 5, 4, 1881100u }, 3);
	ngd_ev_onu(&m, 2181124, b, n, false);
	const char *d = render(&m);
	expect(has(d, "{\"mono_ms\":2181124,\"state\":5,\"previous\":4,\"elapsed_ms\":1881100,\"source\":\"event\","
		      "\"driver_ms\":1881100,\"driver_mono_ms\":2181100}"), "ev: timeline json: driver_ms + driver_mono_ms");
}

/*@ TASKS #538 b (W649): the PLOAM entries the ring loses near a state change are kept */
static u32 alt_ploam(struct ngd_ev *m, u8 *b, u32 i)
{
	/* alternating US Acknowledge / DS Assign_Alloc-ID: no run, no chatter, one entry per message; mono_ms = i */
	u32 n = ploam_el(b, (i & 1) ? NGD_ONU_EV_PLOAM_US : NGD_ONU_EV_PLOAM_DS, 3, (i & 1) ? 9 : 10, (const u8[10]){ 0 });
	ngd_ev_onu(m, i, b, n, false);
	return n;
}

static bool kept_has(const struct ngd_ev *m, u64 t)
{
	u32 n = m->plk_n < NGD_EV_PLK_N ? m->plk_n : NGD_EV_PLK_N;
	for (u32 k = 0; k < n; k++)
		if (m->plk[(m->plk_n - 1u - k) % NGD_EV_PLK_N].t_ms == t) return true;
	return false;
}

static void t_kept(void)
{
	static struct ngd_ev m;
	u8 b[64];
	u32 n, i;
	const char *d;
	/* a change after entry 19 (pl_seq 20): entries 12..27 are kept once the ring loses them; the initial read is no change */
	ngd_ev_init(&m);
	ngd_ev_seed_state(&m, 0, 5, 4, 1);
	for (i = 0; i < 20; i++) alt_ploam(&m, b, i);
	n = words(b, NGD_ONU_EV_STATE, (const u32[]){ 6, 5, 7 }, 3);
	ngd_ev_onu(&m, 20, b, n, false);
	for (; i < 100; i++) alt_ploam(&m, b, i);
	bool win = m.plk_n == NGD_EV_PL_BEFORE + NGD_EV_PL_AFTER;
	for (u64 t = 12; t < 28; t++) win = win && kept_has(&m, t);
	expect(win && !kept_has(&m, 11) && !kept_has(&m, 28), "ev: kept = the 8 entries before and the 8 after a state change");
	expect(!kept_has(&m, 0) && !kept_has(&m, 7), "ev: the initial state read keeps nothing");
	d = render(&m);
	expect(has(d, "\"ploam_kept\":[{\"mono_ms\":27,\"last_ms\":27,\"count\":1,\"dir\":\"us\",\"id\":9,\"name\":\"Acknowledge\",") &&
	       has(d, "{\"mono_ms\":12,\"last_ms\":12,\"count\":1,\"dir\":\"ds\",\"id\":10,\"name\":\"Assign_Alloc-ID\",\"onu_id\":3,"
		      "\"secret\":false,\"info\":\"alloc=0 type=0\",\"ident\":null,\"credential\":null}],\"alarms\":") &&
	       has(d, "\"lost\":{\"timeline\":0,\"ploam\":52,\"alarms\":0,\"link\":0,\"optic_states\":0,\"ploam_kept\":0,\"gaps\":0,\"rx_dips\":0}"),
	       "ev: ploam_kept json: newest first, the ploam shape, lost.ploam_kept");
	/* r605: O5 -> O6 (LOS: no message), the OLT's Deactivate_ONU-ID, O6 -> O2, then a re-activation burst of 60 entries */
	ngd_ev_init(&m);
	for (i = 0; i < 50; i++) alt_ploam(&m, b, i);
	n = words(b, NGD_ONU_EV_STATE, (const u32[]){ 6, 5, 7 }, 3); ngd_ev_onu(&m, 2175013, b, n, false);
	n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 7, 0x05, (const u8[10]){ 0 }); ngd_ev_onu(&m, 2175027, b, n, false);
	n = words(b, NGD_ONU_EV_STATE, (const u32[]){ 2, 6, 7 }, 3); ngd_ev_onu(&m, 2175028, b, n, false);
	for (i = 100; i < 160; i++) alt_ploam(&m, b, 2180000 + i);
	d = render(&m);
	{
		const char *pk = strstr(d, "\"ploam_kept\":[");
		const char *dz = strstr(d, "\"name\":\"Deactivate_ONU-ID\"");
		expect(pk && dz && dz > pk && kept_has(&m, 2175027) && kept_has(&m, 49) && kept_has(&m, 42) && !kept_has(&m, 41),
		       "ev: the message that caused a state change survives the re-activation burst (r605)");
	}
	/* bounded: a change every 4 entries keeps every lost entry, the kept ring holds the newest 32 */
	ngd_ev_init(&m);
	for (i = 0; i < 200; i++) {
		if (!(i & 3)) {
			n = words(b, NGD_ONU_EV_STATE, (const u32[]){ (i >> 2) & 7, 0, 7 }, 3);
			ngd_ev_onu(&m, i, b, n, false);
		}
		alt_ploam(&m, b, i);
	}
	d = render(&m);
	expect(m.plk_n == 152 && kept_has(&m, 151) && kept_has(&m, 120) && !kept_has(&m, 119) &&
	       has(d, "\"optic_states\":0,\"ploam_kept\":120,\"gaps\":0,\"rx_dips\":0}"), "ev: the kept ring is bounded (32, the newest), losses counted");
}

/* the optic getters seed the optics fields once per subscription; events override; servo is derived */ /*@ W629 */
static void t_seed(void)
{
	static struct ngd_ev m;
	struct ngd_opt_seed sd;
	u8 b[64];
	u32 st = 8;
	const char *d;
	ngd_ev_init(&m);
	m.opt.subscribed = true;
	d = render(&m);
	expect(has(d, "\"state\":null,\"state_name\":null,\"state_ms\":null,\"laser_age_s\":null,\"tx_fault\":null,"
		      "\"tx_disable_pin\":null,\"state_source\":null,\"mode\":null,\"loop_mode\":null,\"tx_disable_wired\":null,"
		      "\"tx_fault_wired\":null,\"seed_ms\":null,\"seed_error\":null}"), "ev: seed: before any seed every field is null");
	memset(&sd, 0, sizeof sd);
	sd.ext_ok = sd.age_ok = sd.loop_ok = sd.pin_ok = true;
	sd.ext[3] = 9;                                   /* optic_state_get element 0 */
	sd.ext[4] = 8;                                   /* the state before: not the current one */
	sd.ext[0x1a] = 2;                                /* mode BOSA */
	be32(sd.age, 4242);
	be32(sd.loop, 2);
	be32(sd.pin, 0xff);                              /* TX_DISABLE not wired */
	be32(sd.pin + 4, 7);                             /* TX_FAULT on gpio 7 */
	ngd_ev_seed_optic(&m, 500, &sd);
	d = render(&m);
	expect(has(d, "\"servo_ticks\":0,\"servo_active\":true,\"state\":9,\"state_name\":\"run\",\"state_ms\":500,"
		      "\"laser_age_s\":4242,\"tx_fault\":null,\"tx_disable_pin\":null,\"state_source\":\"getter\",\"mode\":2,"
		      "\"loop_mode\":2,\"tx_disable_wired\":false,\"tx_fault_wired\":true,\"seed_ms\":500,\"seed_error\":null}"),
	       "ev: seed: state = byte 3, mode, age, loop, wiring; servo derived (RUN + BOSA + dual loop); TX rows stay event-only");
	expect(has(d, "\"optic_states\":[]"), "ev: seed: the optic state ring holds events only");
	words(b, NGD_OPT_EV_STATE, &st, 1);
	ngd_ev_optic(&m, 600, b, 12);
	d = render(&m);
	expect(has(d, "\"servo_active\":false,\"state\":8,\"state_name\":\"calibrate\",\"state_ms\":600,") &&
	       has(d, "\"state_source\":\"event\""), "ev: seed: a state event overrides the seed and moves the derived servo");
	st = 9;
	words(b, NGD_OPT_EV_STATE, &st, 1);
	ngd_ev_optic(&m, 700, b, 12);
	expect(m.servo_active, "ev: seed: back in RUN: servo active again");
	be32(sd.loop, 0);                                /* NOLOOP: no servo even in RUN */
	ngd_ev_seed_optic(&m, 800, &sd);
	expect(!m.servo_active && m.opt_state_seeded, "ev: seed: loop mode 0 = no servo; a re-seed takes the state again");
	sd.ext[0x1a] = 3;                                /* BOSA_2: the measure thread posts no tick (only mode == 2) */
	be32(sd.loop, 2);
	ngd_ev_seed_optic(&m, 900, &sd);
	expect(!m.servo_active, "ev: seed: mode BOSA_2 = no servo");
	m.opt.subscribed = false;
	sd.ext[0x1a] = 2;
	ngd_ev_seed_optic(&m, 950, &sd);
	expect(!m.servo_active, "ev: seed: not subscribed = no servo");
	/* a partial seed: what failed keeps its value (null on a fresh model), the error is published */
	ngd_ev_init(&m);
	m.opt.subscribed = true;
	memset(&sd, 0, sizeof sd);
	sd.age_ok = true;
	be32(sd.age, 77);
	sd.err = -25;
	ngd_ev_seed_optic(&m, 1000, &sd);
	d = render(&m);
	expect(has(d, "\"state\":null,") && has(d, "\"laser_age_s\":77,") && has(d, "\"mode\":null,\"loop_mode\":null,") &&
	       has(d, "\"seed_ms\":1000,\"seed_error\":-25}") && !m.servo_active, "ev: seed: partial seed, the error published");
}

/*@ r626 (W713 P3): which changes are MATERIAL (dirty: published within 5 s) and which are counters only (lazy) */
static void t_lazy(void)
{
	static struct ngd_ev m;
	u8 b[128];
	u32 n;
	const u8 z[10] = { 0 }, a1[10] = { 7, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, a2[10] = { 8, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
#define FRESH() (m.dirty = m.lazy = false)
	ngd_ev_init(&m);
	FRESH();
	n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 3, 0x0a, a1);            /* a new PLOAM entry */
	ngd_ev_onu(&m, 1000, b, n, false);
	expect(m.dirty && m.lazy, "lazy: a new PLOAM entry is material");
	FRESH();
	ngd_ev_onu(&m, 2000, b, n, false);                            /* the same message again: the run's count only */
	expect(!m.dirty && m.lazy && m.pl[0].count == 2, "lazy: a run's repeat is a counter");
	FRESH();
	n = ploam_el(b, NGD_ONU_EV_PLOAM_DS, 3, 0x0a, a2);            /* same type, another decode: the run keeps the latest */
	ngd_ev_onu(&m, 3000, b, n, false);
	expect(m.dirty && m.pl_n == 1 && m.pl[0].count == 3, "lazy: a run whose decode changed is material");
	n = ploam_el(b, NGD_ONU_EV_PLOAM_US, 3, 0x08, z);             /* REI: chatter, its error count changes every time */
	ngd_ev_onu(&m, 4000, b, n, false);
	FRESH();
	{
		u8 c[10] = { 0, 0, 0, 9, 3, 0, 0, 0, 0, 0 };
		n = ploam_el(b, NGD_ONU_EV_PLOAM_US, 3, 0x08, c);
	}
	ngd_ev_onu(&m, 5000, b, n, false);
	expect(!m.dirty && m.lazy, "lazy: REI's changing error count is a counter");
	FRESH();
	{
		u32 w[3] = { 5, 4, 0 };
		n = words(b, NGD_ONU_EV_STATE, w, 3);
	}
	ngd_ev_onu(&m, 6000, b, n, false);
	expect(m.dirty, "lazy: a state change is material");
	FRESH();
	{
		u32 w[2] = { 1, 1 };
		n = words(b, NGD_ONU_EV_ALARM, w, 2);
	}
	ngd_ev_onu(&m, 7000, b, n, false);
	expect(m.dirty, "lazy: an alarm is material");
	FRESH();
	n = el(b, NGD_ONU_EV_15MIN, NULL, 0);
	ngd_ev_onu(&m, 8000, b, n, false);
	expect(m.dirty, "lazy: a link-ring entry is material");
	FRESH();
	n = el(b, 30, NULL, 0);                                       /* an unknown id: counted */
	ngd_ev_onu(&m, 9000, b, n, false);
	expect(!m.dirty && m.lazy && m.onu.unknown == 1, "lazy: an unknown element is a counter");
	FRESH();
	n = el(b, NGD_ONU_EV_EXCEPTION, NULL, 0);
	ngd_ev_onu(&m, 9500, b, n, false);
	expect(!m.dirty && m.lazy, "lazy: an element counted in by_id only is a counter");
	FRESH();
	n = el(b, NGD_ONU_EV_15MIN, NULL, 0);
	ngd_ev_onu(&m, 9600, b, n, true);
	expect(m.dirty && m.onu.overflows == 1, "lazy: an overflow is material");
	/* optic */
	m.opt.subscribed = true;
	FRESH();
	{
		u32 w[1] = { 9 };
		n = words(b, NGD_OPT_EV_STATE, w, 1);
	}
	ngd_ev_optic(&m, 10000, b, n);
	expect(m.dirty, "lazy: an optic state is material");
	FRESH();
	n = el(b, 0, NULL, 0);                                        /* exit: counted */
	ngd_ev_optic(&m, 11000, b, n);
	expect(!m.dirty && m.lazy, "lazy: an optic exit element is a counter");
	FRESH();
	n = el(b, NGD_OPT_EV_SERVO, NULL, 0);
	ngd_ev_optic(&m, 12000, b, n);
	FRESH();
	ngd_ev_optic(&m, 12055, b, n);
	expect(!m.dirty && !m.lazy, "lazy: servo ticks are never a reason to write");
#undef FRESH
}

int main(void)
{
	t_mask();
	t_ploam();
	t_state_alarm_link();
	t_bad();
	t_rings();
	t_gaps();
	t_size();
	t_seed();
	t_lazy();
	t_driver_clock();
	t_kept();
	t_rx_dip();
	SAY("ngd_ev_test: %d checks, %d failures\n", checks, fails);
	return fails ? 1 : 0;
}
