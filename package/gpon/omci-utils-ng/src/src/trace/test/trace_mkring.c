/* SPDX-License-Identifier: GPL-2.0-only */
/*@ trace_mkring.c — TEST ONLY: writes a recording file for trace_cli_test.py / trace_equiv.py / agent_test.py: OUR omcid's log
 * (TASKS #632 N2.6) with omcid's own writer (src/common/omci_log.h olog_put; the EXT flag and the origin set as omcid_sys_log.c
 * sets them). Built for MIPS (native big-endian, as omcid writes it) and run under qemu. (W1352: the version-2 ring of the old
 * hook library — this tool's default until then — went with omci_trace's reader of it.)
 *
 *   trace_mkring <out> golden | off | badmagic | small | wrap | changed
 *   trace_mkring <out> grow N                (W1451 SM, `omci_trace --follow`'s writer) as omcid does it: <out> a valid log =
 *                                          mapped shared and continued with N messages in place (seq and clock go on);
 *                                          missing = a new log of N messages (clock from 5000) made as a temp file and
 *                                          renamed into place
 *   trace_mkring <out> text FILE FILL          (W714 P1) the messages of a RECORDING — omci_trace text as pon_watch /
 *                                          tester_report keep it, or --raw — rebuilt by the recording parser
 *                                          (rp_parse), every byte the recording does not hold = FILL (hex, e.g. 00 / ff / 5a),
 *                                          written in order with their recorded clock (the recording's seq is its own: 1..n)
 *   trace_mkring keep DIR FILE FILL         (TASKS #737, W1157) the same recording through omci.log AND omcid's kept-log
 *                                          machine (src/common/omci_keep.h, as omcid_sys_log.c drives it): DIR/omci.log and
 *                                          each kept log made (omci_first.log, omci_latest.log, omci_refused.log), one line
 *                                          per kept log on stdout (records, bytes, 16-KiB pages, how it ended)
 * golden: the answer a rule rewrote also carries a before-image slot (no producer writes one since TASKS #672; never read).
 * changed  (TASKS #632 N2.6) what format 3 holds, with canaries: an ONU-G Get answer whose BEFORE-image slot holds the
 *          serial (CANARYSN), an extended ONU-G Set of 300 bytes whose canary (CANARYTAIL) sits past byte 48, an extended
 *          OLT-G Get answer of 300 bytes (no credential: shown whole)
 *
 * golden    a session of 26 messages both ways: MIB reset / upload / upload next (ONU-G with a canary serial number,
 *           ONU2-G, OLT-G), OLT-G and T-CONT Sets, a GEM port create, an ME 171 VLAN row, errors (instance exists,
 *           unknown ME, an unknown class), an ME 148 password (kept, marked), an AVC, an extended and truncated Get, an answer
 *           the rules changed, a short message, a foreign device id
 * off       3 records, then recording turned off (enabled 0) and 2 more messages offered (not recorded)
 * badmagic  a valid log whose magic is wrong;  small  32 bytes;  wrap  2051 records (~1.1 laps of the log)
 * The canaries (CANARYSN, CANARYLPWD12, CANARYAUTH) are KEPT in the log (TASKS #521): omci_trace prints them
 * only on lines / in records marked secret, and never with --mask or in a default --pcap. rc 0 written, 2 usage/IO. */
#include "omci_cred.h"
#include "omci_log.h"
#include "omci_keep.h"
#include "rec_parse.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include <string.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>

static u32 clk;                                          /* the records' CLOCK_MONOTONIC second */
static u8 lg[OLOG_FILE_BYTES] __attribute__((aligned(8)));
static u8 *dst = lg;                                     /* the log put() writes: lg, or (grow) a log mapped shared */

/* ---- `keep`: a recording replayed through omcid's KEPT-log machine (src/common/omci_keep.h) as
 * omcid_sys_log.c drives it — every record into omci.log (lg), then okeep_record — into DIR/omci.log and the kept logs it made.
 * One line per kept log on stdout: what it holds and what it costs (its bytes, and the 16-KiB pages tmpfs gives it on the unit). */ /*@ TASKS #737, W1157 */
static u8 kept_buf[OKEEP_N][OLOG_KEEP_PIN_BYTES] __attribute__((aligned(8)));
static u32 kept_made[OKEEP_N];
static void *kept_fresh(void *u, u32 which, u32 now_s)
{
	(void)u;
	memset(kept_buf[which], 0, okeep_bytes(which));
	olog_init_fresh(kept_buf[which], okeep_bytes(which), now_s, which + 1u);
	kept_made[which]++;
	return kept_buf[which];
}
static struct okeep keep = { .fresh = kept_fresh };
static bool keep_mode;

/* MK_BEFORE (this tool's own bit, never a record flag): the record carries `before` as its before-image slot —
 * omcid writes none since the policy stage went (omci_log.h); the readers keep reading one */
#define MK_BEFORE 0x100u

/* one message into the log at clk, as omcid_sys_log.c writes it (EXT from the device id, origin "olt", ms 0) */
static void put(u32 dir, const u8 *m, u32 len, u32 flags, const u8 *before, u32 blen)
{
	const u8 *b = (flags & MK_BEFORE) ? before : NULL;
	flags &= ~MK_BEFORE;
	if (len >= 4u && m[3] == OMIO_DEV_EXT) flags |= OLOG_F_EXT;
	{
		u32 seq = olog_put(dst, dir, flags, 3, clk, 0, m, len, b, b ? blen : 0u);
		if (keep_mode)
			okeep_record(&keep, lg, seq, dir, flags, 3, clk, 0, m, len);
	}
}

static void hdr(u32 enabled)
{
	olog_init(lg, sizeof lg, 100, enabled);
}

static u16 tci = 0x8000;

/* a baseline message (downstream 48 bytes with the trailer, upstream 44 = 40 + 00 00 00 28), content as a hex string */
static void one(u32 dir, u32 mt, u32 cls, u32 inst, const char *hex, u32 flags, bool keep_tci)
{
	u8 m[48];
	u32 n = 0;
	memset(m, 0, sizeof m);
	if (!keep_tci) tci++;
	m[0] = (u8)(tci >> 8); m[1] = (u8)tci;
	m[2] = (u8)mt; m[3] = OMIO_DEV_BASE;
	m[4] = (u8)(cls >> 8); m[5] = (u8)cls; m[6] = (u8)(inst >> 8); m[7] = (u8)inst;
	for (const char *p = hex; p[0] && p[1] && n < 32u; p += 2) {
		char t[3] = { p[0], p[1], 0 };
		u32 v = 0;
		parse_u32_full(t, 16, &v);
		m[8 + n++] = (u8)v;
	}
	m[43] = 0x28;
	if (dir == OMIO_DIR_DOWN) { m[44] = 0x12; m[45] = 0x34; m[46] = 0x56; m[47] = 0x78; }
	{
		u8 b[48];                                  /* a MK_BEFORE answer's before-image: result 3 (parameter error) */
		memcpy(b, m, sizeof b);
		b[8] = 0x03;
		put(dir, m, dir == OMIO_DIR_DOWN ? 48u : 44u, flags, b, dir == OMIO_DIR_DOWN ? 48u : 44u);
	}
	clk += 1;
}

static void hexs(char *out, const char *ascii, u32 n)      /* ascii (n bytes, zero-padded) as hex */
{
	u32 k = strlen(ascii);
	for (u32 i = 0; i < n; i++) {
		u8 c = i < k ? (u8)ascii[i] : 0;
		out[2 * i] = "0123456789abcdef"[c >> 4];
		out[2 * i + 1] = "0123456789abcdef"[c & 15];
	}
	out[2 * n] = 0;
}

static void golden(void)
{
	char h[80], v[80], s[80];
	u8 e[80];
	u32 D = OMIO_DIR_DOWN, U = OMIO_DIR_UP, AR = OMIO_MT_AR, AK = OMIO_MT_AK;
	hdr(1);
	clk = 200;
	one(D, AR | 15, 2, 0, "", 0, false);                                     /* MIB reset */
	one(U, AK | 15, 2, 0, "00", 0, true);
	one(D, AR | 13, 2, 0, "", 0, false);                                     /* MIB upload */
	one(U, AK | 13, 2, 0, "0003", 0, true);                                  /* 3 upload next commands */
	one(D, AR | 14, 2, 0, "0000", 0, false);
	hexs(v, "HWTC", 4); hexs(h, "V1.0-SYNTH", 14); hexs(s, "CANARYSN", 8);
	{
		char c[80];
		snprintf(c, sizeof c, "01000000e000%s%s%s", v, h, s);         /* ONU-G uploaded: vendor, version, serial */
		one(U, AK | 14, 2, 0, c, 0, true);
	}
	one(D, AR | 14, 2, 0, "0001", 0, false);
	hexs(h, "SYNTH-EQUIPMENT-ID", 20);
	{
		char c[80];
		snprintf(c, sizeof c, "01010000c000%sa0", h);                 /* ONU2-G uploaded: equipment id, OMCC 0xa0 */
		one(U, AK | 14, 2, 0, c, 0, true);
	}
	one(D, AR | 14, 2, 0, "0002", 0, false);
	one(U, AK | 14, 2, 0, "00830000800048575443", 0, true);                  /* OLT-G uploaded: vendor id HWTC */
	hexs(h, "MA5800-SYNTH", 20);
	{
		char c[80];
		snprintf(c, sizeof c, "c00048575443%s", h);                   /* OLT-G Set: vendor id + equipment id */
		one(D, AR | 8, 131, 0, c, 0, false);
	}
	one(U, AK | 8, 131, 0, "00", 0, true);
	one(D, AR | 9, 256, 0, "e000", 0, false);                                /* Get ONU-G: vendor, version, serial */
	hexs(v, "HWTC", 4); hexs(h, "V1.0-SYNTH", 14); hexs(s, "CANARYS", 7);
	{
		char c[80];
		snprintf(c, sizeof c, "00e000%s%s%s", v, h, s);
		one(U, AK | 9, 256, 0, c, 0, true);
	}
	one(D, AR | 8, 262, 0x8001, "80000400", 0, false);                        /* T-CONT alloc-id 1024 */
	one(U, AK | 8, 262, 0x8001, "00", 0, true);
	one(D, AR | 4, 268, 0x044d, "044d80010300000000", 0, false);              /* GEM port create (set-by-create values) */
	one(U, AK | 4, 268, 0x044d, "07", 0, true);                              /* instance exists */
	one(D, AR | 8, 171, 0x0101, "0400f8000000f8000000000f800000000324", 0, false);   /* untagged -> VID 100 */
	one(U, AK | 8, 171, 0x0101, "00", 0, true);
	hexs(h, "CANARYAUTH", 12);
	{
		char c[80];
		snprintf(c, sizeof c, "6000%s", h);                           /* ME 148: username/password */
		one(D, AR | 8, 148, 1, c, 0, false);
	}
	one(U, AK | 8, 148, 1, "00", 0, true);
	one(U, 17, 256, 0, "010001", 0, false);                                  /* AVC: operational state 1 */
	one(D, AR | 9, 999, 1, "8000", 0, false);
	one(U, AK | 9, 999, 1, "04", 0, true);                                   /* unknown ME */
	one(U, AK | 8, 309, 1, "00", MK_BEFORE, false);                          /* an answer with a before-image */
	/* an extended Get of ONU2-G, 60 bytes: truncated to the first 48 */
	memset(e, 0, sizeof e);
	e[0] = 0x81; e[1] = 0x00; e[2] = OMIO_MT_AR | 9; e[3] = OMIO_DEV_EXT; e[4] = 0x01; e[5] = 0x01; e[9] = 46;
	e[10] = 0x80; e[11] = 0x00;
	for (u32 i = 12; i < 60u; i++) e[i] = (u8)i;
	put(D, e, 60, 0, NULL, 0);
	/* a 5-byte message, a foreign device id */
	put(U, (const u8 *)"\x81\x01\x29\x0a\x00", 5, 0, NULL, 0);
	e[3] = 0x0C;
	put(D, e, 48, 0, NULL, 0);
}

/*@ TASKS #632 N2.6: the records format 3 adds information to (see the header) */
static void changed(void)
{
	u8 m[300], b[48];
	hdr(1);
	clk = 300;
	memset(b, 0, sizeof b);
	b[0] = 0x90; b[1] = 0x01; b[2] = OMIO_MT_AK | 9; b[3] = OMIO_DEV_BASE; b[4] = 0x01; b[5] = 0x00;
	b[9] = 0x20; memcpy(b + 11, "CANARYSN", 8); b[43] = 0x28;               /* Get answer, mask 0x2000: the serial */
	memcpy(m, b, 48);
	memcpy(m + 11, "HWTC0001", 8);                                       /* the before-image held another serial */
	put(OMIO_DIR_UP, m, 44, MK_BEFORE, b, 44);
	clk++;
	memset(m, 0, sizeof m);
	m[0] = 0x90; m[1] = 0x02; m[2] = OMIO_MT_AR | 8; m[3] = OMIO_DEV_EXT; m[4] = 0x01; m[5] = 0x00;
	m[8] = 0x01; m[9] = 0x22;                                                 /* 290 content bytes */
	m[10] = 0x00; m[11] = 0x40;
	for (u32 i = 12; i < 300u; i++) m[i] = (u8)('a' + i % 26);
	memcpy(m + 280, "CANARYTAIL", 10);
	put(OMIO_DIR_DOWN, m, 300, 0, NULL, 0);
	clk++;
	m[1] = 0x03; m[2] = OMIO_MT_AK | 9; m[4] = 0x00; m[5] = 0x83;          /* OLT-G Get answer: nothing secret */
	memcpy(m + 280, "OLTGVISIBL", 10);
	put(OMIO_DIR_UP, m, 300, 0, NULL, 0);
}

static char text[2u << 20];
static struct rp_rec rrec[8192];
static u8 big[65536];

/* a recording -> the log: rp_parse's records, unknown bits = fill; 0 ok, 2 unreadable / nothing parsed */
static int from_text(const char *path, u32 fill)
{
	u32 lines = 0, unp = 0, vunp = 0;
	const char *fmt = NULL;
	int fd = open(path, O_RDONLY, 0);
	long n;
	s32 k;
	if (fd < 0) return 2;
	n = io_read_full(fd, text, sizeof text - 1u);
	close(fd);
	if (n <= 0) return 2;
	k = rp_parse(text, (u32)n, rrec, ARRAY_LEN(rrec), &lines, &unp, &vunp, &fmt);
	if (k <= 0) return 2;
	hdr(1);
	for (s32 i = 0; i < k; i++) {
		const struct rp_rec *r = &rrec[i];
		u32 len = r->len ? r->len : OMIO_TRACE_MSG;
		memset(big, 0, sizeof big);
		for (u32 b = 0; b < RP_MSG; b++)
			big[b] = (u8)((r->msg[b] & r->known[b]) | (fill & (u32)(u8)~r->known[b]));
		clk = r->clock_s;
		put(r->dir, big, len, r->flags & (OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL), NULL, 0);
	}
	return 0;
}

int main(int argc, char **argv, char **envp)
{
	int fd;
	long w;
	(void)envp;
	if (argc == 5 && str_eq(argv[1], "keep")) {
		/*@ trace_mkring keep DIR FILE FILL: the recording through omci.log and the kept-log machine; DIR gets omci.log and
		 * every kept log the machine made; stdout one line per kept log (W1157's measurement) */
		static const char *const name[OKEEP_N] = { "omci_first.log", "omci_latest.log", "omci_refused.log" };
		char p[512];
		u32 fill = 0;
		keep_mode = true;
		if (parse_u32_full(argv[4], 16, &fill) || fill > 0xffu || from_text(argv[3], fill)) return 2;
		snprintf(p, sizeof p, "%s/omci.log", argv[2]);
		fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (fd < 0 || io_write_all(fd, lg, sizeof lg) <= 0) return 2;
		close(fd);
		for (u32 i = 0; i < OKEEP_N; i++) {
			const struct olog_hdr *h = (const struct olog_hdr *)(const void *)kept_buf[i];
			u32 used = OLOG_HDR_BYTES + h->wpos, recs = 0, sz;
			if (!kept_made[i]) { printf("%s: none\n", name[i]); continue; }
			for (u32 q = 0; q < h->wpos; q += sz) {
				const struct olog_rec *r = okeep_rec_at(h, q, &sz);
				if (!sz) break;
				recs += r != NULL;
			}
			printf("%s: made %u; holds %u record(s) (#%u..#%u), %u bytes = %u page(s) of 16 KiB; state %s; not_kept %u; opened_s %u\n",
			       name[i], kept_made[i], recs, recs ? h->tseq : 0u, h->head, used, (used + 16383u) / 16384u,
			       h->state ? olog_end_name(h->state) : "open", h->not_kept, h->opened_s);
			snprintf(p, sizeof p, "%s/%s", argv[2], name[i]);
			fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
			if (fd < 0 || io_write_all(fd, kept_buf[i], okeep_bytes(i)) <= 0) return 2;
			close(fd);
		}
		return 0;
	}
	if (argc == 4 && str_eq(argv[2], "grow")) {
		/*@ W1451 SM: the writer `omci_trace --follow` is tested against — omcid's two ways with the file (omcid_sys_log.c) */
		char tmp[512];
		struct stat st;
		u32 n = 0;
		if (parse_u32_full(argv[3], 10, &n) || !n) return 2;
		fd = open(argv[1], O_RDWR);
		if (fd >= 0) {
			void *m = fstat(fd, &st) ? MAP_FAILED :
				  mmap(NULL, (size_t)st.st_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
			close(fd);
			if (m == MAP_FAILED || olog_check(m, (u64)st.st_size)) return 2;
			dst = m;
			clk = 1000u + ((struct olog_hdr *)m)->head;
			for (u32 k = 0; k < n; k++) one(k & 1u, OMIO_MT_AR | 9, 262, 0x100u + k, "8000", 0, false);
			return munmap(m, (size_t)st.st_size) ? 2 : 0;
		}
		hdr(1);
		clk = 5000;
		for (u32 k = 0; k < n; k++) one(k & 1u, OMIO_MT_AR | 9, 262, 0x200u + k, "8000", 0, false);
		snprintf(tmp, sizeof tmp, "%s.tmp", argv[1]);
		fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (fd < 0) return 2;
		w = io_write_all(fd, lg, sizeof lg);
		close(fd);
		return w > 0 && !rename(tmp, argv[1]) ? 0 : 2;
	}
	if (argc == 5 && str_eq(argv[2], "text")) {
		u32 fill = 0;
		if (parse_u32_full(argv[4], 16, &fill) || fill > 0xffu || from_text(argv[3], fill)) return 2;
	} else if (argc != 3) return 2;
	else if (str_eq(argv[2], "golden")) golden();
	else if (str_eq(argv[2], "changed")) changed();
	else if (str_eq(argv[2], "off")) {
		hdr(1);
		clk = 50;
		for (u32 k = 0; k < 3u; k++) one(OMIO_DIR_DOWN, OMIO_MT_AR | 9, 262, k, "8000", 0, false);
		((struct olog_hdr *)(void *)lg)->enabled = 0;
		for (u32 k = 0; k < 2u; k++) one(OMIO_DIR_DOWN, OMIO_MT_AR | 9, 262, 10 + k, "8000", 0, false);
	} else if (str_eq(argv[2], "badmagic")) {
		hdr(1);
		((struct olog_hdr *)(void *)lg)->magic = 0x4F4D4C48u;
	} else if (str_eq(argv[2], "wrap")) {
		/* 2051 messages: ~1.1 laps of 128 KiB of 64-68-byte records */
		hdr(1);
		for (u32 k = 0; k < 2051u; k++) one(k & 1u, OMIO_MT_AR | 9, 262, k & 0xffffu, "8000", 0, false);
	} else if (!str_eq(argv[2], "small")) return 2;
	fd = open(argv[1], O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) return 2;
	w = io_write_all(fd, lg, str_eq(argv[2], "small") ? 32u : sizeof lg);
	close(fd);
	return w > 0 ? 0 : 2;
}
