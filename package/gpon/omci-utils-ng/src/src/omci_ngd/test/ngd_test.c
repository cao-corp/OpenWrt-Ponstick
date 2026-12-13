/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ngd_test.c — unit tests of ngd_pure.c (host x86_64 + ASan/UBSan, and MIPS under qemu); since W895 also ngd_api.c (t_api). */
#include "ngd.h"
#include "ngd_api.h"
#include "str/str.h"
#include <string.h>
#include <stdio.h>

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

static void t_uci_val(void)
{
	u8 b[8];
	const char *t = "config gpon 'onu'\n\toption vendor_id 'AB\\0C'\n\toption vendor_id 'ZZZZ'\n";
	memset(b, 0x55, sizeof b);
	expect(ngd_uci_val(t, strlen(t), "vendor_id", b, 4), "uci_val found");
	expect(b[0] == 'A' && b[1] == 'B' && b[2] == 0 && b[3] == 'C' && b[4] == 0x55, "uci_val first occurrence, \\0 escape, limit");
	memset(b, 0x55, sizeof b);
	expect(!ngd_uci_val(t, strlen(t), "vendor", b, 4) && b[0] == 0x55, "uci_val needs the whole key + space-quote");
	expect(!ngd_uci_val("option vendor_id 'AB", 20, "vendor_id", b, 4) && b[0] == 0x55, "uci_val needs a closing quote");
	/* content ends at the first NUL */
	static const char nul[] = "x\0option vendor_id 'AB'";
	expect(!ngd_uci_val(nul, sizeof nul - 1, "vendor_id", b, 4), "uci_val stops at NUL");
	/* the length bound is honoured even without a NUL */
	static const char nt[] = { 'o','p','t','i','o','n',' ','k',' ','\'','Q','\'' };
	expect(ngd_uci_val(nt, sizeof nt, "k", b, 4) && b[0] == 'Q', "uci_val bounded input");
	expect(!ngd_uci_val(nt, sizeof nt - 1, "k", b, 4), "uci_val bounded input: quote outside len");
	/* a trailing backslash before the quote is copied, "\\0" = backslash then NUL */
	memset(b, 0x55, sizeof b);
	ngd_uci_val("option k 'a\\'", 13, "k", b, 8);
	expect(b[0] == 'a' && b[1] == '\\' && b[2] == 0x55, "uci_val trailing backslash");
	memset(b, 0x55, sizeof b);
	ngd_uci_val("option k '\\\\0'", 14, "k", b, 8);
	expect(b[0] == '\\' && b[1] == 0 && b[2] == 0x55, "uci_val backslash-backslash-0");
}

static void t_omcid_doc(void)
{
	struct ngd_omcid_facts f;
	struct ngd_state s;
	static const u8 hwtc[4] = { 'H', 'W', 'T', 'C' }, zteg[4] = { 'Z', 'T', 'E', 'G' };
	static u8 eq[OMIO_OLT_EQUIP_LEN], ver[OMIO_OLT_VERSION_LEN];
	static const char doc[] =
		"{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"version\":\"omci-utils-ng omcid 1\",\"pid\":1234,\"omcid\":{\"x\":1,"
		"\"session\":{\"ploam_state\":5},\"mib_state\":{\"gen\":3},\"olt\":{\"known\":true,\"vendor_id\":\"48575443\"},"
		"\"recipe_cycle\":{\"resets\":2},\"detect\":{\"down_seen\":true,\"cycles\":1}},\"uptime_s\":5,\"updated_s\":7}\n";
	static const char quiet[] =
		"{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"version\":\"v\",\"pid\":77,\"omcid\":{\"detect\":{\"down_seen\":false}}}";
	static const char other[] = "{\"schema\":\"omci-ng/1\",\"tool\":\"monitor\",\"pid\":5}";
	static const char old[] = "{\"schema\":\"omci-ng/1\",\"tool\":\"omcid\",\"pid\":9,\"omcid\":{\"version\":1}}";
	expect(ngd_omcid_facts_parse(doc, sizeof doc - 1, &f) && f.pid == 1234 && f.down_seen, "omcid.json: pid, detect.down_seen");
	expect(ngd_omcid_facts_parse(quiet, sizeof quiet - 1, &f) && f.pid == 77 && !f.down_seen, "omcid.json: the provider silent");
	expect(!ngd_omcid_facts_parse(other, sizeof other - 1, &f), "omcid.json: another tool's document is refused");
	expect(ngd_omcid_facts_parse(old, sizeof old - 1, &f) && f.pid == 9 && !f.down_seen, "omcid.json: an omcid before N2.7");
	expect(!ngd_omcid_facts_parse("{\"tool\":\"omcid\",\"pid\":0}", 24, &f), "omcid.json: pid 0 refused");
	memset(&s, 0, sizeof s);
	expect(ngd_state_instance(&s, 77) == NGD_OBS_INSTANCE && s.instances == 1 && s.last_pid == 77, "state: the first pid is an instance");
	expect(ngd_state_instance(&s, 77) == 0 && s.instances == 1, "state: the same pid again (a restarted omci_ngd): nothing");
	expect(ngd_state_instance(&s, 0) == 0, "state: no pid: nothing");
	expect(ngd_state_instance(&s, 78) == NGD_OBS_INSTANCE && s.instances == 2, "state: a new pid");
	memset(eq, 0, sizeof eq);
	memcpy(eq, "MA5800", 6);
	memset(ver, 0x11, sizeof ver);
	/* an OLT-G Set of the equipment id before the OLT named its vendor: stored, not counted, no trigger */
	expect(ngd_state_olt(&s, false, 0x4000u, hwtc, eq, ver) == 0 && !s.have_olt && s.have_equip && !s.have_version && s.olts == 0,
	       "state olt: a Set before the vendor is known: the attribute it names only");
	expect(ngd_state_olt(&s, true, 0x8000u, hwtc, eq, ver) == NGD_OBS_OLT && s.have_olt && !memcmp(s.olt, "HWTC", 4) &&
	       s.olts == 1 && !s.have_version, "state olt: the vendor id named: counted");
	expect(ngd_state_olt(&s, true, 0x2000u, hwtc, eq, ver) == NGD_OBS_OLT && s.have_version && s.olt_version[0] == 0x11 &&
	       s.olts == 2, "state olt: every Set once known is counted (until N2.7: a new Set time)");
	expect(ngd_state_olt(&s, true, 0x8000u, zteg, NULL, NULL) == NGD_OBS_OLT && !memcmp(s.olt, "ZTEG", 4),
	       "state olt: another vendor");
}

static void t_fmt(void)
{
	char h[9], d[11];
	static const u8 o[4] = { 0x48, 0x57, 0x54, 0xaf };
	ngd_hex8(o, h);
	expect(str_eq(h, "485754af"), "hex8 lowercase");
	expect(ngd_udec(0, d) == 1 && str_eq(d, "0"), "udec 0");
	expect(ngd_udec(4294967295u, d) == 10 && str_eq(d, "4294967295"), "udec max");
}

static void t_state(void)
{
	struct ngd_state s, r;
	char b[512];
	u32 n;
	memset(&s, 0, sizeof s);
	s.last_pid = 100; s.instances = 2; s.resets = 3; s.olts = 1; s.olt[0] = 0xab; s.have_olt = 1; s.last_reset_s = 12345;
	n = ngd_state_format(&s, b, sizeof b);
	memset(&r, 0, sizeof r);
	expect(n > 0 && ngd_state_parse(&r, b, n) == 6, "state keys round trip");
	expect(memcmp(&r, &s, sizeof s) == 0, "state round trip exact");
	expect(!strstr(b, "fired=") && !strstr(b, "spawns=") && !strstr(b, "fallback="),
	       "state: the recipe orchestration's keys are gone (TASKS #632 N2.3: omcid's)");
	/* the OLT-G attributes persist too (every byte value, the maximal text still fits the daemon's 512-byte buffer) */
	for (u32 i = 0; i < OMIO_OLT_EQUIP_LEN; i++) s.olt_equip[i] = (u8)(0xf0 + i);
	for (u32 i = 0; i < OMIO_OLT_VERSION_LEN; i++) s.olt_version[i] = (u8)i;
	s.have_equip = s.have_version = 1;
	s.last_pid = s.instances = s.resets = s.olts = s.last_reset_s = 0xffffffffu;
	n = ngd_state_format(&s, b, sizeof b);
	memset(&r, 0, sizeof r);
	expect(n > 0 && ngd_state_parse(&r, b, n) == 8 && memcmp(&r, &s, sizeof s) == 0, "state: OLT-G attributes round trip");
	expect(strstr(b, "olt_equip=f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff00010203\n") != NULL, "state: equipment id as 40 hex digits");
	memset(&r, 0, sizeof r);
	static const char bad_attr[] = "olt_equip=f0f1\nolt_version=zz0102030405060708090a0b0c0d\nolt_equip=\n";
	expect(ngd_state_parse(&r, bad_attr, sizeof bad_attr - 1) == 0 && !r.have_equip && !r.have_version,
	       "state: a malformed attribute is not taken");
	memset(&r, 0, sizeof r);
	/* a file an older daemon wrote (its fired / last_seq / fallback keys are ignored now) */
	static const char junk[] = "fired=1\nlast_seq=x\nolt=zz\nlast_pid=99999999999\n=\nnoeq\nresets=4\nfallback=2\nspawns=3";
	ngd_state_parse(&r, junk, sizeof junk - 1);
	expect(!r.have_olt && r.last_pid == 0 && r.resets == 4, "state parse junk (an older daemon's keys ignored)");
}
/*@ (TASKS #658 F3, W907: the OLT-G decode's cases moved with it — ngd_olt_decode became omcid's pol_olt_note, tested in
 *  src/omcid/pol/test/rules_entry_test.c t_olt; the text form stays here, ngd_attr_text is still this daemon's) */
static void t_olt(void)
{
	char txt[4 * OMIO_OLT_EQUIP_LEN + 1];

	/* the text form: printable ASCII, trailing NUL padding dropped, the rest escaped */
	expect(ngd_attr_text((const u8 *)"V1.2\x01\\\0x\0\0", 10, txt) == 17 && str_eq(txt, "V1.2\\x01\\x5c\\x00x"),
	       "olt text: non-printables and the backslash escaped, trailing NULs dropped");
	expect(ngd_attr_text((const u8 *)"\0\0\0\0", 4, txt) == 0 && txt[0] == 0, "olt text: all NUL = empty");
	expect(ngd_attr_text((const u8 *)"AB \x7f\xff", 5, txt) == 11 && str_eq(txt, "AB \\x7f\\xff"), "olt text: DEL and high bytes");
}

/* the error ring reader against a page written by hand the way omio.c ring_put writes it */
static void ring_rec(struct omio_stats *p, u32 n, u32 dir, u32 cls, u32 inst, u32 action, u32 result, u32 clk)
{
	struct omio_err *e = &p->err[n % OMIO_ERR_SLOTS];
	e->seq = 2u * n + 2u;
	e->clock_s = clk;
	e->me = cls << 16 | inst;
	e->info = dir << 16 | action << 8 | result;
}

static void t_ring(void)
{
	static struct omio_stats pg;
	struct ngd_err o[OMIO_ERR_SLOTS];
	u32 n, ok = 1;

	memset(&pg, 0, sizeof pg);
	expect(ngd_ring_read(&pg, o) == 0, "ring: empty page, no record");
	ring_rec(&pg, 0, OMIO_DIR_UP, 84, 1, 4, 3, 100);
	ring_rec(&pg, 1, OMIO_DIR_DOWN, 65535, 65535, 31, 15, 102);
	pg.err_head = 2;
	n = ngd_ring_read(&pg, o);
	expect(n == 2 && o[0].dir == OMIO_DIR_DOWN && o[0].cls == 65535 && o[0].inst == 65535 && o[0].action == 31 &&
	       o[0].result == 15 && o[0].clock_s == 102 && o[1].dir == OMIO_DIR_UP && o[1].cls == 84 && o[1].inst == 1 &&
	       o[1].action == 4 && o[1].result == 3 && o[1].clock_s == 100, "ring: newest first, every field");
	/* 40 records: the slots hold 24..39, newest first */
	for (u32 k = 0; k < 40; k++) ring_rec(&pg, k, k & 1u, 256 + k, k, 8, 1 + k % 15, 1000 + k);
	pg.err_head = 40;
	n = ngd_ring_read(&pg, o);
	for (u32 k = 0; k < n; k++) ok &= o[k].cls == 256 + 39 - k && o[k].clock_s == 1039 - k;
	expect(n == 16 && ok, "ring: after wrapping, the last 16 records newest first");
	/* a slot being written (odd seq), a slot still holding the previous lap, a slot with a bad field: all skipped */
	pg.err[39 % 16].seq = 2u * 39u + 1u;
	pg.err[38 % 16].seq = 2u * (38u - 16u) + 2u;
	pg.err[37 % 16].info = 2u << 16 | 8u << 8 | 1u;
	n = ngd_ring_read(&pg, o);
	expect(n == 13 && o[0].cls == 256 + 36, "ring: a slot being written is skipped");
	/* head claimed but the record not written yet (seq still the old lap) */
	pg.err_head = 41;
	n = ngd_ring_read(&pg, o);
	expect(n == 12 && o[0].cls == 256 + 36, "ring: a claimed but unwritten record is skipped");
	memset(&pg, 0, sizeof pg);
	ring_rec(&pg, 0, OMIO_DIR_UP, 84, 1, 4, 0, 100);                   /* result 0 is never an error record */
	pg.err_head = 1;
	expect(ngd_ring_read(&pg, o) == 0, "ring: result 0 is refused");
}

static bool has(const char *hay, const char *needle)
{
	return strstr(hay, needle) != NULL;
}

/*@ gpon.onu.omci_record (TASKS #486 P1): absent = 1, the usual UCI false spellings = 0, anything else = 1 */
static void t_trace_enabled(void)
{
	static const struct { const char *text; u32 want; } c[] = {
		{ "config gpon 'onu'\n\toption iopmask '1'\n", 1 },
		{ "config gpon 'onu'\n\toption omci_record '0'\n", 0 },
		{ "config gpon 'onu'\n\toption omci_record '1'\n", 1 },
		{ "config gpon 'onu'\n\toption omci_record 'off'\n", 0 },
		{ "config gpon 'onu'\n\toption omci_record 'no'\n", 0 },
		{ "config gpon 'onu'\n\toption omci_record 'false'\n", 0 },
		{ "config gpon 'onu'\n\toption omci_record 'disabled'\n", 0 },
		{ "config gpon 'onu'\n\toption omci_record 'yes'\n", 1 },
		{ "config gpon 'onu'\n\toption omci_record ''\n", 1 },
		{ "config gpon 'onu'\n\toption omci_recordx '0'\n", 1 },
	};
	bool ok = true;
	for (u32 i = 0; i < ARRAY_LEN(c); i++)
		if (ngd_trace_enabled(c[i].text, strlen(c[i].text)) != c[i].want) {
			ok = false;
			SAY("  omci_record case %u: got %u\n", i, ngd_trace_enabled(c[i].text, strlen(c[i].text)));
		}
	expect(ok, "omci_record: absent/1/yes/empty = record, 0/no/off/false/disabled = off, a longer key is another key");
	/*@ the whole file is read (Wake's lib_hook read 4095 bytes; the daemon reads up to NGD_GPON_MAX) */
	static char big[6000];
	memset(big, '#', 5000);
	strcpy(big + 5000, "\n\toption omci_record '0'\n");
	expect(ngd_trace_enabled(big, strlen(big)) == 0, "trace: omci_record past byte 4095 is read");
}

/*@ TASKS #632 W832: ngd_omci_parse — omci_stats.json read back at omcid's start (the counters continue across a restart) only
 * when the renderer gives the section's bytes back; max = the maximal document t_json just rendered (every counter 2^32-1, a
 * full ring, the longest tally) */
static void tput(struct omio_stats *pg, u32 dir, u32 cls, u32 inst, u32 action, u32 result, u32 clk);
static void t_omci_parse(const char *max, u32 maxlen)
{
	static struct omio_stats pg, out, out2;
	static struct ngd_err errs[OMIO_ERR_SLOTS];
	static char b[NGD_JSON_CAP + 64], b2[NGD_JSON_CAP + 64], scratch[NGD_JSON_CAP];
	strbuf sb;
	u32 n, i;
	char *p;
	expect(ngd_omci_parse(max, maxlen, &out, scratch, sizeof scratch) == 0 && out.created_s == 0xffffffffu &&
	       out.err_head == OMIO_ERR_SLOTS && out.mib_upload_last_s == 0xffffffffu && out.me[0][OMIO_ME_ERR] == 0xffffffffu,
	       "parse: the maximal omci_stats.json reads back (16 errors, every counter 2^32-1)");
	/* a real page: counters, an AR+AK message (arak[3]: the renderer shows sums only), a ring of 20 records (wrapped) */
	memset(&pg, 0, sizeof pg);
	pg.created_s = 11; pg.attaches = 2; pg.short_msg = 3; pg.other_dev = 4; pg.send_fail = 5;
	pg.mib_reset = 7; pg.mib_reset_last_s = 80; pg.mib_upload = 9; pg.mib_upload_last_s = 90;
	for (i = 0; i < 2; i++) {
		pg.dir[i].last_s = 100 + i;
		pg.dir[i].extended = 2 + i;
		pg.dir[i].arak[0] = 1; pg.dir[i].arak[1] = 10 + i; pg.dir[i].arak[2] = 20 + i; pg.dir[i].arak[3] = 2;
		pg.dir[i].action[8] = 30 + i; pg.dir[i].action[31] = 3;
		pg.dir[i].result[0] = 7; pg.dir[i].result[3] = 1 + i; pg.dir[i].result[15] = 1;
	}
	for (i = 0; i < OMIO_ME_SLOTS; i++) pg.me[i][i % 4] = 40 + i;
	for (i = 0; i < 20; i++) tput(&pg, i & 1u ? OMIO_DIR_UP : OMIO_DIR_DOWN, 256 + i, i, 8, 1 + i % 15, 200 + i);
	n = ngd_ring_read(&pg, errs);
	sb_init(&sb, b, NGD_JSON_CAP);
	omng_env_open(&sb, "omci_stats", "omci-utils-ng omcid 1", 77);
	sb_puts(&sb, ",\"omci_stats\":");
	ngd_omci_json(&sb, &pg, errs, n, NULL);
	omng_env_close(&sb, 1, 2);
	expect(ngd_omci_parse(b, sb.len, &out, scratch, sizeof scratch) == 0, "parse: a page's document reads back");
	expect(out.created_s == 11 && out.attaches == 2 && out.short_msg == 3 && out.other_dev == 4 && out.send_fail == 5 &&
	       out.mib_reset == 7 && out.mib_reset_last_s == 80 && out.mib_upload == 9 &&
	       out.mib_upload_last_s == 90 && out.dir[1].last_s == 101 && out.dir[1].extended == 3 && out.dir[1].action[8] == 31 &&
	       out.dir[0].result[15] == 1 && out.me[12][0] == 52 && out.me[3][3] == 43,
	       "parse: every counter where it was (ME slots, both directions, the stamps)");
	expect(out.dir[0].arak[0] == 1 && out.dir[0].arak[1] == 12 && out.dir[0].arak[2] == 22 && out.dir[0].arak[3] == 0,
	       "parse: AR / AK read as their sums (arak[3] folded: the document shows only ar = [2]+[3], ak = [1]+[3])");
	expect(out.err_head == 16 && out.err[15].seq == 32 && out.err[0].seq == 2 && out.err[15].me == ((256u + 19u) << 16 | 19u) &&
	       out.err[0].me == ((256u + 4u) << 16 | 4u) && out.err[15].clock_s == 219u,
	       "parse: the ring rebuilt from last_errors, newest last (record 15 = the newest)");
	sb_init(&sb, b2, NGD_JSON_CAP);
	n = ngd_ring_read(&out, errs);
	omng_env_open(&sb, "omci_stats", "omci-utils-ng omcid 1", 77);
	sb_puts(&sb, ",\"omci_stats\":");
	ngd_omci_json(&sb, &out, errs, n, NULL);
	omng_env_close(&sb, 1, 2);
	expect(!strcmp(b, b2), "parse: the counters it read render the same document");
	/* refused whole: a counter the renderer would not write (a derived sum edited), no section, cut, escape */
	p = strstr(b2, "\"messages\":");
	expect(p && (p[11] = p[11] == '9' ? '8' : '9', ngd_omci_parse(b2, sb.len, &out2, scratch, sizeof scratch) == -1),
	       "parse: a derived sum that does not match its counters -> refused");
	p = strstr(b, "\"actions\":[");
	expect(p && (p[11] = p[11] == '0' ? '1' : '0', ngd_omci_parse(b, sb.len, &out2, scratch, sizeof scratch) == -1),
	       "parse: an action count that does not match `messages` -> refused");
	expect(ngd_omci_parse("{\"x\":1}", 7, &out2, scratch, sizeof scratch) == -1, "parse: no omci_stats section -> refused");
	expect(ngd_omci_parse(max, maxlen / 2u, &out2, scratch, sizeof scratch) == -1, "parse: a cut document -> refused");
	expect(ngd_omci_parse(max, maxlen, &out2, scratch, 64) == -1, "parse: a scratch too small to prove it -> refused");
	strlcpy(b, "{\"omci_stats\":{\"page\":{\"crea\\\"ted_s\":1}}}", sizeof b);
	expect(ngd_omci_parse(b, (u32)strlen(b), &out2, scratch, sizeof scratch) == -1, "parse: an escape -> refused");
	strlcpy(b, "{\"omci_stats\":{\"page\":{\"created_s\":99999999999}}}", sizeof b);
	expect(ngd_omci_parse(b, (u32)strlen(b), &out2, scratch, sizeof scratch) == -1, "parse: a number over 2^32-1 -> refused");
}

/*@ ngd.json body (the envelope tail is omng_publish's): shape, bounds, and nothing secret — W1224: no member written as a
 * constant; and the counters' renderer, ngd_omci_json — OUR omcid's omci_stats.json section (src/omcid/omcid_sys_stats.c) */
static void t_json(void)
{
	static struct omio_stats pg;
	static char b[NGD_JSON_CAP + 64];
	struct ngd_state s;
	strbuf sb;
	struct ngd_json_in in;
	struct ngd_ub_view ub;

	memset(&s, 0, sizeof s);
	memset(&pg, 0, sizeof pg);
	memset(&ub, 0, sizeof ub);
	s.have_olt = 1;
	memcpy(s.olt, "H\x01TC", 4);
	s.have_equip = 1;
	memcpy(s.olt_equip, "EQ\"1\\", 5);
	in = (struct ngd_json_in){ &s, 42, 0, 0, 0, NULL };
	sb_init(&sb, b, sizeof b);
	ngd_json_body(&sb, &in);
	expect(sb_ok(&sb), "json fits");
	expect(str_startswith(b, "{\"schema\":\"omci-ng/1\",\"tool\":\"omci_ngd\",\"version\":\"" NGD_VERSION "\",\"pid\":42,\"omci_ngd\":{"),
	       "json envelope head");
	expect(!has(b, "uptime_s") && !has(b, "updated_s"), "json body has no envelope times");
	expect(has(b, "\"olt\":{\"known\":true,\"hex\":\"48015443\",\"ascii\":\"H.TC\",\"vendor_id\":\"H\\\\x01TC\","
		      "\"equipment_id\":\"EQ\\\"1\\\\x5c\",\"olt_version\":null}"), "json olt hex + printable ascii + OLT-G identity");
	/* the members written as constants are gone — cfg, the recipe cycle's and the datagrams' state keys, olt.override_*,
	 * the neutral counters `omci`, olt_remote, the engine, the five unsubscribed event counters */ /*@ W1224 */
	expect(!has(b, "\"cfg\"") && !has(b, "\"fired\"") && !has(b, "\"fallback") && !has(b, "\"override_") && !has(b, "\"omci\":") &&
	       !has(b, "\"olt_remote\"") && !has(b, "\"engine\"") && !has(b, "\"spawn") && !has(b, "\"write_fail\"") &&
	       !has(b, "\"last_seq\"") && !has(b, "\"provisioned\"") && !has(b, "\"policy_loaded\""),
	       "json: no member written as a constant (W1224)");
	expect(has(b, "\"state\":{\"last_pid\":0,\"instances\":0,\"resets\":0,\"olts\":0,\"last_reset_s\":0},\"olt\":{"),
	       "json: the state this daemon observes");
	s.instances = 3;
	s.last_pid = 900;
	s.resets = 2;
	s.olts = 5;
	s.last_reset_s = 77;
	sb_init(&sb, b, sizeof b);
	ngd_json_body(&sb, &in);
	expect(has(b, "\"state\":{\"last_pid\":900,\"instances\":3,\"resets\":2,\"olts\":5,\"last_reset_s\":77},"),
	       "json: what this daemon observes (pid, instances, resets, olts, last_reset_s)");
	expect(has(b, "\"olt_version\":null},\"trace\":{"), "json: olt, then trace");
	expect(has(b, "\"ubus\":{\"connected\":false,\"subscribed\":false,\"connects\":0,\"lost\":0,\"timeouts\":0,\"objects\":0,"
		      "\"removed\":0,\"bad\":0,\"events\":{\"mib_reset\":0,\"olt_identity\":0}}}") && b[sb.len - 1] == '}',
	       "json: the ubus section (TASKS #632 N2.7) closes the document: the two events subscribed");
	ub.up = ub.subscribed = true;
	ub.connects = 2;
	ub.lost = 1;
	ub.events[1] = 9;
	in.ub = &ub;
	sb_init(&sb, b, sizeof b);
	ngd_json_body(&sb, &in);
	expect(has(b, "\"ubus\":{\"connected\":true,\"subscribed\":true,\"connects\":2,\"lost\":1,") && has(b, "\"olt_identity\":9}"),
	       "json: the ubus counters");
	expect(has(b, "},\"trace\":{\"present\":false,\"records\":0,\"enabled\":false},\"ubus\":{"),
	       "json: trace section between olt and ubus, absent log = present false");
	in.trace_present = 1;
	in.trace_records = 812;
	in.trace_enabled = 1;
	sb_init(&sb, b, sizeof b);
	ngd_json_body(&sb, &in);
	expect(has(b, "\"trace\":{\"present\":true,\"records\":812,\"enabled\":true},\"ubus\":{"),
	       "json: trace section of a log (TASKS #486 P1, N2.6)");
	s.have_olt = s.have_equip = 0;
	sb_init(&sb, b, sizeof b);
	ngd_json_body(&sb, &in);
	expect(has(b, "\"olt\":{\"known\":false,\"hex\":\"\",\"ascii\":\"\",\"vendor_id\":null,\"equipment_id\":null,"
		      "\"olt_version\":null}"), "json olt unknown: identity null");

	/* ngd_omci_json: the page decoded (omci_stats.json's section) */
	pg.dir[OMIO_DIR_DOWN].action[8] = 3;
	pg.dir[OMIO_DIR_DOWN].arak[2] = 3;
	pg.dir[OMIO_DIR_UP].result[0] = 2;
	pg.dir[OMIO_DIR_UP].result[3] = 1;
	pg.dir[OMIO_DIR_UP].result[9] = 4;
	pg.me[7][OMIO_ME_SET] = 3;                        /* slot 7 = class 171 */
	pg.me[0][OMIO_ME_ERR] = 1;
	pg.send_fail = 7;
	static const struct ngd_err errs[2] = { { OMIO_DIR_UP, 84, 1, 4, 3, 1234 }, { OMIO_DIR_DOWN, 65535, 2, 8, 15, 1 } };
	sb_init(&sb, b, sizeof b);
	ngd_omci_json(&sb, &pg, errs, 2, NULL);
	expect(sb_ok(&sb) && str_startswith(b, "{\"page\":{\"created_s\":0,") && b[sb.len - 1] == '}', "omci object: an object");
	expect(has(b, "\"down\":{\"messages\":3,\"last_s\":0,\"ar\":3,\"ak\":0,") &&
	       has(b, "\"actions\":[0,0,0,0,0,0,0,0,3,0,"), "omci: down decoded");
	expect(has(b, "\"errors\":5,") && has(b, "\"results\":[2,0,0,1,0,0,0,0,0,4,0,0,0,0,0,0]"), "omci: up results / errors");
	expect(has(b, "\"171\":{\"create\":0,\"delete\":0,\"set\":3,\"err\":0}") &&
	       has(b, "\"other\":{\"create\":0,\"delete\":0,\"set\":0,\"err\":1}},\"last_errors\":["), "omci: me table, other last");
	expect(has(b, "\"last_errors\":[{\"direction\":\"up\",\"class\":84,\"instance\":1,\"action\":4,\"result\":3,\"clock_s\":1234},"
		      "{\"direction\":\"down\",\"class\":65535,\"instance\":2,\"action\":8,\"result\":15,\"clock_s\":1}],"
		      "\"refused\":null}"), "omci: error ring in the order given, then the tally (none given = null)");
	expect(has(b, "\"send_fail\":7,\"mib\":{") && !has(b, "post_fail") && !has(b, "present"),
	       "omci: send_fail, then mib (W1224: no post_fail, no page.present)");
	/* the largest documents: ngd.json (every counter at 2^32-1, the ubus object at its longest) and the omci object
	 * with a maximal ring and tally (omci_stats.json's section) each fit NGD_JSON_CAP with the envelope */
	memset(&s, 0xff, sizeof s);
	memset(&ub, 0xff, sizeof ub);
	ub.up = ub.subscribed = true;
	in = (struct ngd_json_in){ &s, 0x7fffffff, 1, 0xffffffffu, 1, &ub };
	sb_init(&sb, b, NGD_JSON_CAP);
	ngd_json_body(&sb, &in);
	omng_env_close(&sb, 0xffffffffu, 0xffffffffu);
	expect(sb_ok(&sb), "json: the maximal ngd.json fits NGD_JSON_CAP");
	SAY("ngd_test: maximal ngd.json %u bytes (cap %u)\n", sb.len, NGD_JSON_CAP);
	memset(&pg, 0xff, sizeof pg);
	static struct ngd_err maxerr[OMIO_ERR_SLOTS];
	for (u32 i = 0; i < OMIO_ERR_SLOTS; i++) maxerr[i] = (struct ngd_err){ OMIO_DIR_DOWN, 65535, 65535, 31, 15, 0xffffffffu };
	static struct ngd_tally maxtally;                     /* the tally at its longest */ /*@ #592 */
	memset(&maxtally, 0xff, sizeof maxtally);
	maxtally.n = NGD_TALLY_N;
	maxtally.seen = maxtally.partial = true;              /* (bools: never 0xff, UBSan) */
	for (u32 i = 0; i < NGD_TALLY_N; i++) maxtally.e[i].action = 31, maxtally.e[i].result = 15;
	sb_init(&sb, b, NGD_JSON_CAP);
	omng_env_open(&sb, "omci_stats", "omci-utils-ng omcid 1", 0x7fffffff);
	sb_puts(&sb, ",\"omci_stats\":");
	ngd_omci_json(&sb, &pg, maxerr, OMIO_ERR_SLOTS, &maxtally);
	omng_env_close(&sb, 0xffffffffu, 0xffffffffu);
	expect(sb_ok(&sb), "omci: the maximal omci_stats.json fits NGD_JSON_CAP (omcid_sys_stats.c's buffer)");
	expect(has(b, "\"refused\":{\"partial\":true,\"lost\":4294967295,") &&
	       has(b, "{\"class\":65535,\"instance\":65535,\"action\":31,\"result\":15,\"n\":4294967295,"
		      "\"first_s\":4294967295,\"last_s\":4294967295}]}}"),
	       "omci: the maximal tally is in it");
	SAY("ngd_test: maximal omci_stats.json %u bytes (cap %u)\n", sb.len, NGD_JSON_CAP);
	t_omci_parse(b, sb.len);
	/* the escaper: quotes, backslash, control and high bytes */
	sb_init(&sb, b, 64);
	omng_json_strn(&sb, "a\"b\\c\n\x01\xe9z", 9);
	expect(str_eq(b, "\"a\\\"b\\\\c\\u000a\\u0001\\u00e9z\""), "json string escaping");
	sb_init(&sb, b, 64);
	omng_json_strn(&sb, "ab\0cd", 5);
	expect(str_eq(b, "\"ab\""), "json string stops at NUL");
}


/*@ (TASKS #658 F3, W907: the re-run and vlan_injector-run machines moved to omcid's src/omcid/pol/pol_runs.c, their cases to
 *  src/omcid/pol/test/pol_trig_test.c t_mach_rerun / t_mach_inj) */

/* gpon.onu.olt_vendor (the fallback run's machine and need names moved to omcid: pol_trig_test.c t_mach_fb) */ /*@ TASKS #511 */
static void tput(struct omio_stats *pg, u32 dir, u32 cls, u32 inst, u32 action, u32 result, u32 clk)
{
	u32 n = pg->err_head;
	struct omio_err *r = &pg->err[n % OMIO_ERR_SLOTS];
	r->clock_s = clk;
	r->me = cls << 16 | inst;
	r->info = dir << 16 | action << 8 | result;
	r->seq = 2u * n + 2u;
	pg->err_head = n + 1u;
}

static const struct ngd_tally_e *tget(const struct ngd_tally *t, u32 cls, u32 inst, u32 action, u32 result)
{
	for (u32 i = 0; i < t->n; i++)
		if (t->e[i].cls == cls && t->e[i].inst == inst && t->e[i].action == action && t->e[i].result == result)
			return &t->e[i];
	return NULL;
}

static u32 tn(const struct ngd_tally *t, u32 cls, u32 inst, u32 action, u32 result)
{
	const struct ngd_tally_e *e = tget(t, cls, inst, action, result);
	return e ? e->n : 0u;
}

static void t_tally(void)
{
	static struct omio_stats pg;
	static struct ngd_tally t;
	static char b[NGD_JSON_CAP];
	strbuf sb;
	u32 g, k;
	memset(&pg, 0, sizeof pg);
	ngd_tally_init(&t);
	ngd_tally_sync(&t, NULL);
	expect(!t.seen && t.n == 0, "tally: no page, nothing read");
	ngd_tally_sync(&t, &pg);
	expect(t.seen && !t.partial && t.n == 0 && t.cycle_s == 0, "tally: the first look at an empty page is complete");
	/*@ the live unit's r639 bring-up (MEO, Huawei OLT; W768 §1): identity / vendor probes refused BEFORE the first MIB reset */
	tput(&pg, OMIO_DIR_UP, 373, 0, 9, 4, 37);
	tput(&pg, OMIO_DIR_UP, 350, 0, 9, 4, 37);
	tput(&pg, OMIO_DIR_UP, 350, 0, 9, 4, 37);
	tput(&pg, OMIO_DIR_UP, 256, 0, 9, 6, 37);              /* busy: not a refusal */
	tput(&pg, OMIO_DIR_DOWN, 2, 0, 15, 4, 37);             /* a downstream record: not ours */
	pg.mib_reset = 1;
	pg.mib_reset_last_s = 37;
	ngd_tally_sync(&t, &pg);                                /* its datagram */
	expect(t.n == 2 && tn(&t, 373, 0, 9, 4) == 1 && tn(&t, 350, 0, 9, 4) == 2 && t.cycle_s == 37,
	       "tally: the probes before the MIB reset are kept (reads), busy and downstream are not counted");
	/* cycle 1's set-up refusals, read at a tick */
	tput(&pg, OMIO_DIR_UP, 292, 0x101, 4, 4, 39);
	tput(&pg, OMIO_DIR_UP, 334, 3, 4, 1, 39);
	tput(&pg, OMIO_DIR_UP, 334, 4, 4, 1, 39);
	ngd_tally_sync(&t, &pg);
	expect(t.n == 5 && tn(&t, 292, 0x101, 4, 4) == 1 && tn(&t, 334, 3, 4, 1) == 1, "tally: the cycle's refused writes");
	/* cycle 2's refusals and the next MIB reset land between two looks (the r639 trace: writes at 45 s, then the reset at
	 * 45 s): the ring is read up to the reset as the ENDING cycle — its writes go */
	tput(&pg, OMIO_DIR_UP, 292, 0x101, 4, 4, 45);
	tput(&pg, OMIO_DIR_UP, 334, 3, 4, 1, 45);
	tput(&pg, OMIO_DIR_UP, 334, 4, 4, 1, 45);
	pg.mib_reset = 2;
	pg.mib_reset_last_s = 45;
	g = t.gen;
	ngd_tally_sync(&t, &pg);
	expect(t.n == 2 && tn(&t, 292, 0x101, 4, 4) == 0 && tn(&t, 350, 0, 9, 4) == 2 && t.cycle_s == 45 && t.gen != g,
	       "tally: a MIB reset ends the cycle — its writes forgotten (also those read only now), the reads kept");
	tput(&pg, OMIO_DIR_UP, 292, 0x101, 4, 4, 47);
	tput(&pg, OMIO_DIR_UP, 334, 3, 4, 1, 47);
	tput(&pg, OMIO_DIR_UP, 334, 4, 4, 1, 47);
	ngd_tally_sync(&t, &pg);
	expect(t.n == 5 && tn(&t, 292, 0x101, 4, 4) == 1 && tn(&t, 334, 4, 4, 1) == 1, "tally: the current cycle's writes");
	g = t.gen;
	ngd_tally_sync(&t, &pg);
	expect(t.gen == g, "tally: a look with nothing new changes nothing (the publisher's key)");
	/* the OLT's 15-min PM polls (r605: ME 341, Get + Get current data on two instances, refused 1) push the set-up out of
	 * the 16-slot ring; read at every tick, the tally keeps the set-up AND counts the polls */
	for (k = 0; k < 6; k++) {
		tput(&pg, OMIO_DIR_UP, 341, 1, 9, 1, 300 + 900 * k);
		tput(&pg, OMIO_DIR_UP, 341, 1, 28, 1, 300 + 900 * k);
		tput(&pg, OMIO_DIR_UP, 341, 2, 9, 1, 300 + 900 * k);
		tput(&pg, OMIO_DIR_UP, 341, 2, 28, 1, 300 + 900 * k);
		ngd_tally_sync(&t, &pg);
	}
	expect(tn(&t, 292, 0x101, 4, 4) == 1 && tn(&t, 334, 3, 4, 1) == 1 && tn(&t, 341, 1, 9, 1) == 6 &&
	       tn(&t, 341, 2, 28, 1) == 6 && t.lost == 0 && tget(&t, 341, 1, 9, 1)->first_s == 300 &&
	       tget(&t, 341, 1, 9, 1)->last_s == 4800, "tally: the set-up survives 24 newer answers (the ring holds 16)");
	/* more than the ring holds between two looks: the overwritten ones are LOST (counted), the rest read */
	for (k = 0; k < OMIO_ERR_SLOTS + 4u; k++) tput(&pg, OMIO_DIR_UP, 247, 1, 18, 5, 5000);
	ngd_tally_sync(&t, &pg);
	expect(t.lost == 4 && tn(&t, 247, 1, 18, 5) == OMIO_ERR_SLOTS, "tally: an overrun counts the lost records");
	/* a record still being written (odd seq) is lost, not misread */
	tput(&pg, OMIO_DIR_UP, 247, 1, 18, 5, 5001);
	pg.err[(pg.err_head - 1u) % OMIO_ERR_SLOTS].seq -= 1u;
	ngd_tally_sync(&t, &pg);
	expect(t.lost == 5 && tn(&t, 247, 1, 18, 5) == OMIO_ERR_SLOTS, "tally: a torn record is lost");
	/* the JSON */
	sb_init(&sb, b, sizeof b);
	ngd_tally_json(&sb, &t);
	expect(sb_ok(&sb) && str_startswith(b, "{\"partial\":false,\"lost\":5,\"dropped\":0,\"cycle_s\":45,\"items\":[") &&
	       has(b, "{\"class\":350,\"instance\":0,\"action\":9,\"result\":4,\"n\":2,\"first_s\":37,\"last_s\":37}") &&
	       has(b, "{\"class\":292,\"instance\":257,\"action\":4,\"result\":4,\"n\":1,\"first_s\":47,\"last_s\":47}") &&
	       strstr(b, "]}") == b + sb.len - 2, "tally json");
	sb_init(&sb, b, sizeof b);
	ngd_tally_json(&sb, NULL);
	expect(str_eq(b, "null"), "tally json: none = null");
	/*@ (TASKS #658 F3, W907: ngd_tally_instance is deleted — the tally lives in omcid since N2.7 and starts with each instance) */
	/* a full table: the READ seen longest ago makes room (its answers counted as dropped); with only writes, dropped */
	ngd_tally_init(&t);
	memset(&pg, 0, sizeof pg);
	ngd_tally_sync(&t, &pg);
	for (k = 0; k < NGD_TALLY_N; k++) {
		tput(&pg, OMIO_DIR_UP, 1000 + k, 0, k ? 9 : 9, 4, 100 + k);
		if (k % 8 == 7) ngd_tally_sync(&t, &pg);
	}
	tput(&pg, OMIO_DIR_UP, 1000, 0, 9, 4, 200);             /* class 1000 seen again: no longer the oldest */
	tput(&pg, OMIO_DIR_UP, 2000, 0, 4, 4, 201);             /* a write: class 1001's read (the oldest) makes room */
	ngd_tally_sync(&t, &pg);
	expect(t.n == NGD_TALLY_N && tn(&t, 2000, 0, 4, 4) == 1 && tn(&t, 1001, 0, 9, 4) == 0 && tn(&t, 1000, 0, 9, 4) == 2 &&
	       t.dropped == 1, "tally: full — the oldest read makes room");
	ngd_tally_init(&t);
	memset(&pg, 0, sizeof pg);
	ngd_tally_sync(&t, &pg);
	for (k = 0; k < NGD_TALLY_N + 1u; k++) {
		tput(&pg, OMIO_DIR_UP, 1000 + k, 0, 8, 3, 100);
		if (k % 8 == 7) ngd_tally_sync(&t, &pg);
	}
	ngd_tally_sync(&t, &pg);
	expect(t.n == NGD_TALLY_N && tn(&t, 1000 + NGD_TALLY_N, 0, 8, 3) == 0 && t.dropped == 1,
	       "tally: full of the cycle's writes — the new answer is dropped, no write is evicted");
	/* a late first look (omci_ngd restarted while omcid ran): partial; a write before the cycle's reset second is the old
	 * cycle's, the reads and the cycle's writes are taken */
	ngd_tally_init(&t);
	memset(&pg, 0, sizeof pg);
	tput(&pg, OMIO_DIR_UP, 350, 0, 9, 4, 5);
	tput(&pg, OMIO_DIR_UP, 171, 1, 8, 3, 9);
	tput(&pg, OMIO_DIR_UP, 171, 2, 8, 3, 10);
	pg.mib_reset = 3;
	pg.mib_reset_last_s = 10;
	ngd_tally_sync(&t, &pg);
	expect(t.partial && t.cycle_s == 10 && tn(&t, 350, 0, 9, 4) == 1 && tn(&t, 171, 1, 8, 3) == 0 && tn(&t, 171, 2, 8, 3) == 1,
	       "tally: a late first look is partial and keeps the cycle's writes only");
	/* a look LATE after a reset (its datagram lost: the 2 s tick finds the counter moved): a write stamped after the reset's
	 * clock step is the new cycle's and counts; one stamped in the step itself is taken for the ending cycle's */
	tput(&pg, OMIO_DIR_UP, 84, 5, 4, 3, 10);
	tput(&pg, OMIO_DIR_UP, 84, 6, 4, 3, 12);
	pg.mib_reset = 4;
	pg.mib_reset_last_s = 10;
	ngd_tally_sync(&t, &pg);
	expect(t.cycle_s == 10 && tn(&t, 84, 5, 4, 3) == 0 && tn(&t, 84, 6, 4, 3) == 1 && tn(&t, 171, 2, 8, 3) == 0 &&
	       tn(&t, 350, 0, 9, 4) == 1, "tally: a late look after a reset keeps the writes stamped after the reset's step");
	ngd_tally_init(&t);
	for (k = 0; k < 30; k++) tput(&pg, OMIO_DIR_UP, 350, 0, 9, 4, 11);
	ngd_tally_sync(&t, &pg);
	expect(t.partial && t.lost == 0 && tn(&t, 350, 0, 9, 4) == OMIO_ERR_SLOTS, "tally: a late first look reads the ring's 16");
	/*@ TASKS #632 N2.7: the tally OUR omcid keeps (omcid_sys_stats.c) starts at omcid's start — what the ring holds then is an
	 * earlier omcid's: not counted, not partial; the answers after it are */
	ngd_tally_baseline(&t, &pg);
	expect(t.seen && !t.partial && t.n == 0 && t.err_seen == pg.err_head && t.resets_seen == pg.mib_reset && t.cycle_s == 10,
	       "tally baseline: the ring so far is not this process's");
	tput(&pg, OMIO_DIR_UP, 292, 1, 4, 4, 20);
	ngd_tally_sync(&t, &pg);
	expect(!t.partial && t.lost == 0 && tn(&t, 292, 1, 4, 4) == 1 && tn(&t, 350, 0, 9, 4) == 0, "tally baseline: then counted");
	ngd_tally_baseline(&t, NULL);
	expect(!t.seen && t.n == 0, "tally baseline: no page = a fresh tally (its first look decides)");
}

#if !defined(__mips__)
#include <stdlib.h>
#include <sys/stat.h>
/*@ TASKS #632 N2.7: omci_stats.json as OUR omcid writes it (omcid_sys_stats.c: the envelope + ngd_omci_json of its page, ring and
 * tally) for test-status-json (NGD_STATUS_JSON=<dir> on the host: <dir>/omci_stats/omci_stats.json + .canaries). The canary sits
 * in clock_s — the one word no renderer publishes (TASKS #632 W832: the page's reserved words, the canary's place until then,
 * went with the page): it shows in the document, as a decimal number, only if the renderer leaked the clock word */
static void status_fixture(void)
{
	const char *dir = getenv("NGD_STATUS_JSON");
	static struct omio_stats pg;
	static struct ngd_tally t;
	static struct ngd_err errs[OMIO_ERR_SLOTS];
	static char b[NGD_JSON_CAP + 64], path[512];
	static const char canary[] = "1128353345";       /* 0x43414E41 = "CANA" */
	strbuf sb;
	u32 nerr;
	FILE *f;
	if (!dir || !*dir) return;
	memset(&pg, 0, sizeof pg);
	pg.created_s = 20;
	pg.attaches = 2;
	pg.clock_s = 0x43414E41u;
	pg.dir[OMIO_DIR_DOWN].action[4] = 12;
	pg.dir[OMIO_DIR_DOWN].arak[2] = 12;
	pg.dir[OMIO_DIR_UP].result[4] = 2;
	pg.mib_reset = 1;
	pg.mib_reset_last_s = 30;
	ngd_tally_baseline(&t, &pg);
	tput(&pg, OMIO_DIR_UP, 65000, 1, 4, 4, 31);
	tput(&pg, OMIO_DIR_UP, 350, 0, 9, 4, 32);
	ngd_tally_sync(&t, &pg);
	nerr = ngd_ring_read(&pg, errs);
	sb_init(&sb, b, NGD_JSON_CAP);
	omng_env_open(&sb, "omci_stats", "omci-utils-ng omcid 1", 4242);
	sb_puts(&sb, ",\"omci_stats\":");
	ngd_omci_json(&sb, &pg, errs, nerr, &t);
	omng_env_close(&sb, 5, 40);
	expect(sb_ok(&sb) && !has(b, canary), "status fixture: the document, no clock word");
	snprintf(path, sizeof path, "%s/omci_stats", dir);
	mkdir(path, 0755);
	snprintf(path, sizeof path, "%s/omci_stats/omci_stats.json", dir);
	f = fopen(path, "w");
	if (f) {
		fwrite(b, 1, sb.len, f);
		fclose(f);
	}
	expect(f != NULL, "status fixture: written");
	snprintf(path, sizeof path, "%s/omci_stats/omci_stats.canaries", dir);
	f = fopen(path, "w");
	if (f) {
		fprintf(f, "%s\n", canary);
		fclose(f);
	}
}
#else
static void status_fixture(void) {}
#endif

/*@ ================================================================== W895 (TASKS #657 C1 + C3): versions and events (ngd_api.c) */
/* a recording sink: every event as one line "<type> k=v k=v …", the subscriber switchable, a send that can fail */
static char rec[8192];
static char cur[512];
static bool rec_sub = true, rec_fail_next, rec_null_begin;
static u32 rec_n;

static void ra(const char *k, const char *v)
{
	size_t l = strlen(cur);
	snprintf(cur + l, sizeof cur - l, " %s=%s", k, v);
}
static void r_u32(void *u, const char *n, uint32_t v) { char b[16]; (void)u; snprintf(b, sizeof b, "%u", v); ra(n, b); }
static void r_u64(void *u, const char *n, uint64_t v) { char b[24]; (void)u; snprintf(b, sizeof b, "%llu", (unsigned long long)v); ra(n, b); }
static void r_bool(void *u, const char *n, bool v) { (void)u; ra(n, v ? "true" : "false"); }
static void r_str(void *u, const char *n, const char *v) { (void)u; ra(n, v); }
static void r_nop(void *u) { (void)u; }
static void r_open(void *u, const char *n) { (void)u; (void)n; }
static int r_topen(void *u, const char *n) { (void)u; (void)n; return -1; }
static int r_tput(void *u, const char *p, uint32_t n) { (void)u; (void)p; (void)n; return -1; }
static uint32_t r_room(void *u) { (void)u; return 0; }
static const struct ngd_ub_rb rec_rb = { NULL, r_u32, r_u64, r_bool, r_str, r_open, r_nop, r_topen, r_tput, r_nop, r_nop, r_room };
static bool s_sub(void *u) { (void)u; return rec_sub; }
static const struct ngd_ub_rb *s_begin(void *u) { (void)u; if (rec_null_begin || !rec_sub) return NULL; cur[0] = 0; return &rec_rb; }
static int s_send(void *u, const char *type)
{
	size_t l = strlen(rec);
	(void)u;
	if (rec_fail_next) { rec_fail_next = false; return -1; }
	snprintf(rec + l, sizeof rec - l, "%s%s\n", type, cur);
	rec_n++;
	return 0;
}
static const struct ngd_api_evsink rec_sink = { NULL, s_sub, s_begin, s_send };

static void be32p(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
/* one ONU / optic FIFO element {u32 id, u32 len} + words, big-endian, as the drivers write it */
static void onu_el(struct ngd_ev *m, u64 now, u32 id, u32 nw, const u32 *w)
{
	u8 e[64];
	be32p(e, id);
	be32p(e + 4, 4u * nw);
	for (u32 i = 0; i < nw; i++) be32p(e + 8 + 4 * i, w[i]);
	ngd_ev_onu(m, now, e, 8u + 4u * nw, false);
}
static void opt_el(struct ngd_ev *m, u64 now, u32 id, u32 nw, const u32 *w)
{
	u8 e[64];
	be32p(e, id);
	be32p(e + 4, 4u * nw);
	for (u32 i = 0; i < nw; i++) be32p(e + 8 + 4 * i, w[i]);
	ngd_ev_optic(m, now, e, 8u + 4u * nw);
}

static void t_api(void)
{
	static struct ngd_ev m;
	struct ngd_api_ann a;
	const u64 fnv_a = 0xaf63dc4c8601ec8cull;          /* FNV-1a 64 of "a" (the published test vector) */
	u64 v = ngd_api_seq("a", 1, "", 0);
	expect(v == ((fnv_a ^ (fnv_a >> 53)) & ((1ull << 53) - 1u)), "api: seq = FNV-1a 64 folded to 53 bits");
	expect(ngd_api_seq("ab", 2, "", 0) == ngd_api_seq("a", 1, "b", 1), "api: seq of body + tail = seq of the whole text");
	expect(ngd_api_seq("{\"x\":1,\"uptime_s\":5", 20, "}\n", 2) != ngd_api_seq("{\"x\":1,\"uptime_s\":6", 20, "}\n", 2),
	       "api: one byte of the tail moves the seq");
	expect(ngd_api_seq("", 0, "", 0) != 0 && ngd_api_seq("", 0, "", 0) < (1ull << 53), "api: seq never 0, under 2^53");

	ngd_ev_init(&m);
	memset(&a, 0, sizeof a);
	rec[0] = 0;
	rec_n = 0;
	{ u32 w[3] = { 1, 0, 5 }; onu_el(&m, 100, 3, 3, w); }   /* before the object: events.json's, not an event */
	ngd_api_announce(&a, &m, 1, &rec_sink);
	expect(a.primed && rec_n == 0 && a.ev == 0, "api: the first look takes the marks and sends nothing");
	rec_sub = false;
	{ u32 w[3] = { 2, 1, 6 }; onu_el(&m, 200, 3, 3, w); }
	ngd_api_announce(&a, &m, 2, &rec_sink);
	expect(rec_n == 0 && a.ev == 0 && a.tl_n == m.tl_n && a.inv_seq == 2, "api: no subscriber: nothing built, nothing counted");
	rec_sub = true;
	/* pushed in this order, at these times: alarm 2000, state 1000, link 1200, interval end 1300, optic state 1500, link 1500 */
	{ u32 w[2] = { 1, 1 }; onu_el(&m, 2000, 18, 2, w); }
	{ u32 w[3] = { 3, 2, 7 }; onu_el(&m, 1000, 3, 3, w); }
	{ u32 w[5] = { 0, 0, 1, 4, 2 }; onu_el(&m, 1200, 13, 5, w); }
	onu_el(&m, 1300, 14, 0, NULL);
	{ u32 w[1] = { 9 }; opt_el(&m, 1500, 1, 1, w); }
	{ u32 w[5] = { 1, 1, 0, 0, 0 }; onu_el(&m, 1500, 13, 5, w); }
	ngd_api_announce(&a, &m, 3, &rec_sink);
	expect(!strcmp(rec,
		"ploam.state ev=1 state=3 prev=2 mono_ms=1000 source=event\n"
		"link ev=2 port=0 old=0 new=1 speed=4 duplex=2 mono_ms=1200\n"
		"link ev=3 port=1 old=1 new=0 speed=0 duplex=0 mono_ms=1500\n"
		"optic.state ev=4 state=9 name=run mono_ms=1500\n"
		"alarm ev=5 source=onu kind=alarm id=1 name=signal_fail on=true mono_ms=2000\n"
		"inventory ev=6 inv_seq=3\n"), "api: every new ring entry once, in time order across the rings; interval_end not evented");
	rec[0] = 0;
	ngd_api_announce(&a, &m, 3, &rec_sink);
	expect(rec[0] == 0 && a.ev == 6, "api: nothing new: nothing sent");
	/* a ring that overwrote entries before their turn: their numbers are skipped (the subscriber's gap) */
	for (u32 i = 0; i < 40; i++) { u32 w[3] = { i % 8, (i + 7) % 8, i }; onu_el(&m, 3000 + i, 3, 3, w); }
	ngd_api_announce(&a, &m, 3, &rec_sink);
	expect(a.lost == 8 && a.ev == 6 + 40 && strstr(rec, "ploam.state ev=15 state=0 prev=7 mono_ms=3008 ") == rec &&
	       strstr(rec, "ploam.state ev=46 state=7 prev=6 mono_ms=3039 "), "api: 8 overwritten: ev 7..14 skipped, 15..46 sent");
	/* a send that fails: its number is used (the gap tells the subscriber) */
	rec[0] = 0;
	rec_fail_next = true;
	{ u32 w[2] = { 2, 1 }; onu_el(&m, 5000, 18, 2, w); onu_el(&m, 5001, 18, 2, w); }
	ngd_api_announce(&a, &m, 3, &rec_sink);
	expect(a.undelivered == 1 && a.ev == 48 && strstr(rec, "alarm ev=48 ") == rec, "api: an undelivered event keeps its number");
	/* a subscriber that went between the look and the build: nothing built, nothing counted */
	rec[0] = 0;
	rec_null_begin = true;
	{ u32 w[2] = { 3, 0 }; onu_el(&m, 6000, 18, 2, w); }
	ngd_api_announce(&a, &m, 3, &rec_sink);
	rec_null_begin = false;
	expect(rec[0] == 0 && a.ev == 48 && a.al_n == m.al_n, "api: no builder: the entry is passed, no number used");
}

int main(void)
{
	t_uci_val();
	t_omcid_doc();
	t_fmt();
	t_state();
	t_olt();
	t_ring();
	t_trace_enabled();
	t_json();
	t_tally();
	t_api();
	status_fixture();
	expect(ngd_guard_age(5000, 1500) == 3500 && ngd_guard_age(5000, 5000) == 0 && ngd_guard_age(5000, 5003) == 0 &&
	       ngd_guard_age(2, 0xfffffffeu) == 4, "guard age: a beat ahead of the clock is 0, never a wrapped 2^32");
	SAY("ngd_test: %d checks, %d failures\n", checks, fails);
	return fails ? 1 : 0;
}
