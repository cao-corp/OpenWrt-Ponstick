/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_swdl.c — TASKS #622 (DECISIONS D36): ME 7 in its PRETEND mode — the OLT's software download runs to completion,
 * the image is kept in RAM through the capture seams, never installed; Activate / Commit are pretended and persisted; and
 * the OLT-requests record (omcid_oltreq.c). omcid_test_swimage.c keeps the REFUSE mode's (#375's) byte-for-byte answers.
 *
 * What is pinned:
 *   · a whole baseline download through the DRIVER's window (the test plays mod_onu's download test mode, W425 §5: the AR = 0
 *     sections never reach omcid; at the AR = 1 section the window — every section's 31 bytes, the AR = 1 one last — is what
 *     /proc/driver/onu/gpe_omci_dl_data serves): every byte captured, CRC, SHA-256, uImage header + version trailer, End 6 then
 *     0, ME 7's attributes at every step, Activate / Commit, the pretence saved, the re-registration asked for once;
 *   · the window refusals (empty, stale, unreadable -> 1, the OLT re-sends), an AR = 0 section reaching omcid (switch to the
 *     messages), an extended download (test mode off, the messages), bad CRC / wrong size / oversize / not a uImage, the
 *     memory rule (not kept, kept then dropped), the 15-min timeout, a MIB reset mid-download and after a stored one;
 *   · persistence: the saved pretence reloaded at the next start shows the OLT's image running + committed; a moved real
 *     state drops it; REFUSE mode ignores it; an Activate of a REAL slot (no download — W868, sudo's CIG / Nokia OLT: checks
 *     named "swdl loop") reads back too and presents that slot running + committed with the version it presented, so the OLT
 *     that looped on it (23 Activates in one report) activates once — synthetic (t_swdl_real_slot) and, with
 *     OMCID_SWDL_LOOP_RECORDINGS (make test-omcid-swdl-loop), his recorded sessions (t_swdl_loop_recorded);
 *   · ⛔ THE GUARD: across every scenario no seam but the allowed ones is reached — no env write, no reboot, no deferred
 *     action, no EEPROM / UNI ioctl, no driver ioctl through ctx (the test mode goes through its own hook) — and every path
 *     the record allows for writing is a RAM file or the pretence file (omcid_swdl_path_ok);
 *   · the End's version readers (TASKS #622 follow-up 2026-10-17, OMCID-FIX(swdl cramfs version); checks named "swdl reader"):
 *     a uImage never reads the capture back; a cramfs (built by test/omcid_test_fwver.c) is read AS IT ARRIVES (W850,
 *     OMCID-FIX(swdl stream version): kept, not kept or with an unreadable copy alike) and stored with its /etc/sys.cfg SWVER,
 *     then pretended on Activate; unknown / malformed / no window and no copy = stock2's refusal; the document's image_format /
 *     version_source / version_why / cramfs;
 *   · the matrix (W850, checks named "swdl stream"): synthetic images past the window's head pushed admitted, refused at the
 *     Start and dropped mid-way get the same answers and ME 7 values; the one layout the window cannot hold falls back to the
 *     kept copy; and, with OMCID_SWDL_IMAGES (make test-omcid-swdl-real), the stashed real pushes ("swdl real");
 *   · the record: escape, the write allowlist, the pretence file format, the document's keys (and, with
 *     OMCID_STATUS_JSON=<dir> on the host, the document + its canary for status_check.py: `make test-omcid-status`).
 */
#include "omcid_test.h"
#include "omcid_swimage.h"
#include "omcid_equip.h"
#include "omcid_oltreq.h"
#include "omcid_fwver.h"
#include "omcid_fwfmt.h"
#include "omcid_swstream.h"   /*@ W1451 FWC */
#include "omcid_test_fwver.h"
#include "omcid_config.h"   /* the configured software version */ /*@ TASKS #621 */
#include "omcid_profile.h"  /* a resolved configuration set in force, as the daemon sets it */ /*@ W1334 §5.6 (part O2) */
#include "omcid_persona.h"
#include "omcid_ubusapi.h"  /* omcid_mib_origin */
#include "str/str.h"
#include "crc32/crc32.h"
#include "sha256/sha256.h"
#include <string.h>
#include <errno.h>
#include <unistd.h>

#if !defined(__mips__)
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#endif

#define IMG_SIZE 3000u                      /* 97 baseline sections: windows of 32 / 32 / 32 / 1 */
#define WIN 32u                             /* sections per window (the Start's content[0] = 31) */
#define CANARY "ZZOLTFWCANARY7Q"            /* planted in the image body: the document must never echo it */
static const char PUSHED_VER[] = "PUSHED-V9.8.7X";   /* 14 bytes at size - 142 */
static const char FIELD24[] = "FIELD24-ABCDEFGHIJKLMNOP";   /* 24 bytes at size - 166 */

/* ================================================================================ the seams */
static struct {
	const char *env_name[8];
	const char *env_value[8];
	u32 nenv;
	const char *mtd;
	u64 clock;
	/* forbidden: must stay 0 */
	u32 nreboot, ndefer, nsfp, nuni;
	u32 nsfp_other;                         /* EEPROM calls other than the identity READ a MIB build makes (ONU-G / ONU2-G
	                                           init, stock2 0x420884 / 0x4218aa: OMCID_IOC_SFP_EEPROM_GET) */ /*@ W868 */
	/* allowed, recorded */
	u32 ntm; bool tm_last; int tm_rc;
	u8 win[OMCID_SWDL_WINDOW_MAX + 64]; long wlen; u32 nwin;
	long mem; u32 nmem;
	u32 nyield, yield_asked; long yield_has, yield_rc;   /* the logger (mem_yield): what it holds, or its failure (< 0) */ /*@ W857 */
	u8 cap0[IMG_SIZE + 64]; u8 *cap; u32 capmax;  /* the capture: cap0, or a real image's buffer (t_swdl_real) */
	u32 caplen; bool cap_open; u32 nbegin, nend, nkept; int begin_rc; int write_rc;
	bool have_bin; u32 ndrop; int drop_rc;
	u32 nread; int read_rc;                 /* the End's reader 2 reading the kept capture back */
	char saved[1024]; u32 savedlen; bool have_file; u32 nsave, ndel;
	u32 nrereg, rereg_ms;
	u32 nlog; char last[300]; u32 npub;
} T;
static u8 g_img[IMG_SIZE];
static struct mib g_mib;
static struct omci_ctx g_ctx;
static struct cap g_cap;

static int t_env_get(void *u, const char *name, char *buf, u32 cap)
{
	(void)u;
	for (u32 i = 0; i < T.nenv; i++)
		if (strcmp(T.env_name[i], name) == 0) {
			strlcpy(buf, T.env_value[i], cap);
			return 0;
		}
	return OMCID_ENV_ABSENT;
}
static void env_put(const char *name, const char *value)
{
	for (u32 i = 0; i < T.nenv; i++)
		if (strcmp(T.env_name[i], name) == 0) {
			T.env_value[i] = value;
			return;
		}
	T.env_name[T.nenv] = name;
	T.env_value[T.nenv++] = value;
}
static u64 t_clock(void *u) { (void)u; return T.clock; }
static int t_reboot(void *u, u32 d) { (void)u; (void)d; T.nreboot++; return 0; }
static int t_defer(void *u, u32 d, u16 c, u16 i, u16 t, u8 dev) { (void)u; (void)d; (void)c; (void)i; (void)t; (void)dev; T.ndefer++; return 0; }
static int t_sfp(void *u, u32 d, u32 c, void *p, u32 s)
{
	(void)u; (void)d; (void)p; (void)s;
	T.nsfp++;
	if (c != OMCID_IOC_SFP_EEPROM_GET)
		T.nsfp_other++;
	return -1;
}
static int t_uni(struct omci_ctx *c, u16 id) { (void)c; (void)id; T.nuni++; return 0; }
static long t_mtd(void *u, char *buf, u32 cap) { (void)u; return T.mtd ? (long)strlcpy(buf, T.mtd, cap) : -1; }
static int t_tm(void *u, bool on) { (void)u; T.ntm++; T.tm_last = on; return T.tm_rc; }
static long t_win(void *u, u8 *buf, u32 cap)
{
	(void)u;
	T.nwin++;
	if (T.wlen < 0)
		return T.wlen;
	if ((u32)T.wlen > cap)
		return -1;
	memcpy(buf, T.win, (u32)T.wlen);
	return T.wlen;
}
static long t_mem(void *u) { (void)u; T.nmem++; return T.mem; }
/* the logger asked for kb: it gives back what it holds (MemAvailable rises by that), or fails (yield_rc < 0: no logger,
 * killed mid-request, no answer within the bound) */ /*@ W857 */
static bool g_yield_on;                  /* setup() wires t_yield only when a case asks for it */
static long t_yield(void *u, u32 kb)
{
	long g;
	(void)u;
	T.nyield++;
	T.yield_asked = kb;
	if (T.yield_rc < 0)
		return T.yield_rc;
	g = (long)kb < T.yield_has ? (long)kb : T.yield_has;
	T.yield_has -= g;
	T.mem += g;
	return g;
}
static int t_cap_begin(void *u, u32 size)
{
	(void)u; (void)size;
	T.nbegin++;
	if (T.begin_rc)
		return T.begin_rc;
	T.cap_open = true;
	T.caplen = 0;
	return 0;
}
static int t_cap_write(void *u, const u8 *p, u32 n)
{
	(void)u;
	if (!T.cap_open || T.write_rc || T.caplen + n > T.capmax)
		return T.write_rc ? T.write_rc : -1;
	memcpy(T.cap + T.caplen, p, n);
	T.caplen += n;
	return 0;
}
static int t_cap_end(void *u, bool keep, char *path, u32 cap)
{
	(void)u;
	T.nend++;
	T.cap_open = false;
	if (keep) {
		T.nkept++;
		T.have_bin = true;
		strlcpy(path, OMCID_SWDL_CAPTURE_FILE, cap);
	} else {
		T.caplen = 0;
		path[0] = 0;
	}
	return 0;
}
/* reader 2's read of the COMPLETE kept capture (never the part being written) */
static long t_cap_read(void *u, u32 off, u8 *buf, u32 n)
{
	(void)u;
	T.nread++;
	if (T.read_rc)
		return T.read_rc;
	if (!T.have_bin || T.cap_open)
		return -ENOENT;
	if (off >= T.caplen)
		return 0;
	if (n > T.caplen - off)
		n = T.caplen - off;
	memcpy(buf, T.cap + off, n);
	return (long)n;
}
/* the complete capture's removal (the memory rule's pressure release) */
static int t_cap_drop(void *u)
{
	(void)u;
	T.ndrop++;
	if (T.drop_rc)
		return T.drop_rc;
	if (!T.have_bin)
		return -ENOENT;
	T.have_bin = false;
	T.caplen = 0;
	return 0;
}
static int t_load(void *u, struct omcid_swdl_pretend *p)
{
	(void)u;
	if (!T.have_file)
		return -1;
	return omcid_swdl_pretend_parse(T.saved, T.savedlen, p);
}
static int t_save(void *u, const struct omcid_swdl_pretend *p)
{
	strbuf sb;
	(void)u;
	if (!p) {
		T.ndel++;
		T.have_file = false;
		return 0;
	}
	T.nsave++;
	sb_init(&sb, T.saved, sizeof T.saved);
	omcid_swdl_pretend_render(p, &sb);
	T.savedlen = sb.len;
	T.have_file = sb_ok(&sb);
	return T.have_file ? 0 : -1;
}
static int t_rereg(void *u, u32 ms, const char *why) { (void)u; (void)why; T.nrereg++; T.rereg_ms = ms; return 0; }
/*@ W1462 SW: the kernel's boot id — wired by setup() only when a case asks for it (g_boot_on); a "restart of the unit" is a new
 * g_bootid, a daemon restart or the in-process re-registration keeps it */
static bool g_boot_on;
static u8 g_bootid[16];
static int t_boot(void *u, u8 out[16]) { (void)u; memcpy(out, g_bootid, 16); return 0; }
static void t_log(void *u, int prio, const char *line) { (void)u; (void)prio; T.nlog++; strlcpy(T.last, line, sizeof T.last); }
static void t_pub(void *u, const char *doc, u32 len) { (void)u; (void)doc; (void)len; T.npub++; }

#define MTD_HDR "dev:    size   erasesize  name\nmtd0: 00040000 00010000 \"uboot\"\nmtd1: 00080000 00010000 \"uboot_env\"\n"
static const char MTD_IMAGE0_RUNS[] = MTD_HDR "mtd2: 00740000 00010000 \"linux\"\nmtd3: 00500000 00010000 \"rootfs\"\n"
	"mtd4: 00100000 00010000 \"rootfs_data\"\nmtd5: 00800000 00010000 \"image1\"\n";
/*@ W868: image 1 booting (U-Boot names it "linux", the other slot "image0"; committed_image 1) — sudo's unit in every report
 * (port_scoping/tester_logs/2026-10-22_sudo_cig/, the BUILD files: /proc/mtd, committed_image=1, both slots valid) */
static const char MTD_IMAGE1_RUNS[] = MTD_HDR "mtd2: 00740000 00010000 \"image0\"\nmtd3: 00800000 00010000 \"linux\"\n"
	"mtd4: 001f0000 00010000 \"kernel\"\nmtd5: 00610000 00010000 \"rootfs\"\nmtd6: 00170000 00010000 \"rootfs_data\"\n";
static bool g_runs1;                        /* setup(): the unit runs image 1 (committed 1) instead of image 0 */
static bool g_env_planned;                  /*@ setup(): the boot loader's versions are the W868 ones (own_setup) */

/* the image: a uImage header (magic, arch MIPS, a name), a body with the canary, the version trailer stock2 reads */
static void make_image(void)
{
	for (u32 i = 0; i < IMG_SIZE; i++)
		g_img[i] = (u8)(i * 13u + 7u);
	memset(g_img, 0, 64);
	g_img[0] = 0x27; g_img[1] = 0x05; g_img[2] = 0x19; g_img[3] = 0x56;
	g_img[28] = 5; g_img[29] = 5; g_img[30] = 2; g_img[31] = 3;          /* os linux, arch MIPS, type kernel, comp lzma */
	memcpy(g_img + 32, "OLT-PUSHED-TEST", 15);
	memcpy(g_img + 500, CANARY, sizeof CANARY - 1u);
	memcpy(g_img + IMG_SIZE - 166u, FIELD24, 24);
	memcpy(g_img + IMG_SIZE - 142u, PUSHED_VER, 14);
}

static void setup(u32 mode, long mem)
{
	struct omcid_equip_hooks h;
	struct omcid_swimage_hooks sh;
	struct omcid_oltreq_hooks oh;
	bool file = T.have_file;
	char saved[1024];
	u32 savedlen = T.savedlen;
	memcpy(saved, T.saved, sizeof saved);
	memset(&T, 0, sizeof T);
	T.have_file = file;                      /* the pretence file survives a "power cycle" */
	memcpy(T.saved, saved, sizeof saved);
	T.savedlen = savedlen;
	T.cap = T.cap0;
	T.capmax = sizeof T.cap0;
	env_put("image0_is_valid", "1");
	env_put("image1_is_valid", "1");
	env_put("committed_image", g_runs1 ? "1" : "0");
	env_put("image0_version", g_env_planned ? "PLANNED-AOCK38" : "REAL-IMAGE0-V1");
	env_put("image1_version", g_env_planned ? "STANDBY-AOCK12" : "REAL-IMAGE1-V0");
	T.mtd = g_runs1 ? MTD_IMAGE1_RUNS : MTD_IMAGE0_RUNS;
	T.mem = mem;
	T.clock = 1000000000u;
	make_image();
	omcid_swimage_config_reset();
	omcid_equip_config_reset();
	omcid_oltreq_reset();
	memset(&h, 0, sizeof h);
	h.env_get = t_env_get; h.reboot = t_reboot; h.test_defer = t_defer;
	h.sfp_ioctl = t_sfp; h.uni_lock = t_uni; h.clock_us = t_clock;
	omcid_equip_hooks_set(&h);
	memset(&sh, 0, sizeof sh);
	sh.proc_mtd = t_mtd; sh.test_mode = t_tm; sh.dl_window = t_win; sh.mem_kb = t_mem;
	sh.mem_yield = g_yield_on ? t_yield : NULL;
	sh.cap_begin = t_cap_begin; sh.cap_write = t_cap_write; sh.cap_end = t_cap_end; sh.cap_drop = t_cap_drop;
	sh.cap_read = t_cap_read;
	sh.pretend_load = t_load; sh.pretend_save = t_save; sh.reregister = t_rereg;
	sh.boot_id = g_boot_on ? t_boot : NULL;
	omcid_swimage_hooks_set(&sh);
	omcid_swimage_mode_set(mode);
	memset(&oh, 0, sizeof oh);
	oh.log = t_log; oh.publish = t_pub; oh.pid = 4242;
	omcid_oltreq_hooks_set(&oh);
	mib_init(&g_mib);
	cap_ctx(&g_ctx, &g_mib, &g_cap);
	(void)mib_me_create(&g_mib, 7, 0, NULL);
	(void)mib_me_create(&g_mib, 7, 1, NULL);
	g_cap.total = g_cap.n = 0;
	T.nreboot = T.ndefer = T.nsfp = T.nuni = 0;
}
static void done(void)
{
	omcid_swimage_config_reset();
	omcid_equip_config_reset();
	omcid_oltreq_reset();
}

/*@ W868's guard across re-registrations: each MIB build reads the identity from the EEPROM (a READ, stock2's init) — anything
 * else, as expect_guard */
static void expect_guard_rebuilt(const char *what)
{
	char n[160];
	snprintf(n, sizeof n, "%s: no env write / reboot / deferred action / EEPROM call but the MIB build's identity reads / UNI "
		 "lock / driver ioctl through ctx", what);
	expect(T.nreboot == 0 && T.ndefer == 0 && T.nsfp_other == 0 && T.nuni == 0 && g_cap.total == 0, n);
}

/* the guard: nothing but the allowed seams */
static void expect_guard(const char *what)
{
	char n[120];
	snprintf(n, sizeof n, "%s: no env write / reboot / deferred action / EEPROM / UNI lock / driver ioctl through ctx", what);
	expect(T.nreboot == 0 && T.ndefer == 0 && T.nsfp == 0 && T.nuni == 0 && g_cap.total == 0, n);
}

static const u8 *d7(u16 inst)
{
	struct me *me = mib_me_find(&g_mib, 7, inst);
	return me ? me->data : NULL;
}
static int sw_x(u8 action, u16 inst, const u8 *content, u32 clen, u8 *rsp, struct omci_msg *r)
{
	return xfer(&g_ctx, &g_mib, 0x0700, action, 7, inst, content, clen, rsp, r) == 0 ? (int)OMCI_BASELINE_LEN : -1;
}
/* one section through the class's handler (the AR = 0 "no reply" contract needs the handler's return) */
static enum omci_result section(u16 inst, bool ar, u8 secno, const u8 *data, u32 n, struct omci_rsp *rsp)
{
	u8 q[OMCI_BASELINE_LEN], c[32];
	struct omci_msg m;
	struct me *me = mib_me_find(&g_mib, 7, inst);
	const struct me_class *cls = mib_class_lookup(&g_mib, 7);
	memset(c, 0, sizeof c);
	c[0] = secno;
	memcpy(c + 1, data, n);
	(void)omci_frame_baseline(q, 0x0702, (u8)(OMCI_ACT_SW_DL_SECTION | (ar ? OMCI_MT_AR : 0)), 7, inst, c, 32);
	if (omci_parse(q, sizeof q, &m) != 0 || !me || !cls)
		return OMCI_MR_PROC_ERR;
	memset(rsp, 0, sizeof *rsp);
	omci_rsp_start(rsp, &m);
	return cls->actions[OMCI_ACT_SW_DL_SECTION](&g_ctx, &g_mib, me, &m, rsp);
}
static void start_c(u8 *c, u8 window, u32 size)
{
	memset(c, 0, 32);
	c[0] = window;
	c[1] = (u8)(size >> 24); c[2] = (u8)(size >> 16); c[3] = (u8)(size >> 8); c[4] = (u8)size;
}
static void end_c(u8 *c, u32 crc, u32 size)
{
	memset(c, 0, 32);
	c[0] = (u8)(crc >> 24); c[1] = (u8)(crc >> 16); c[2] = (u8)(crc >> 8); c[3] = (u8)crc;
	c[4] = (u8)(size >> 24); c[5] = (u8)(size >> 16); c[6] = (u8)(size >> 8); c[7] = (u8)size;
}
/* the 31 bytes of section s (zero padding past the image: the driver copies the frame's 31 bytes whatever they are) */
static void sect_bytes(u32 s, u8 out[31])
{
	memset(out, 0, 31);
	for (u32 i = 0; i < 31; i++)
		if (s * 31u + i < IMG_SIZE)
			out[i] = g_img[s * 31u + i];
}
/* play the driver for window w (sections w*WIN .. ): build the window the proc file serves, then deliver ONLY the AR = 1
 * section to omcid. Returns the answer's result byte (0xff: no answer). */
static u8 driver_window(u16 inst, u32 w)
{
	u32 first = w * WIN, nsec = (IMG_SIZE + 30u) / 31u, last = first + WIN < nsec ? first + WIN : nsec;
	u8 b[31];
	struct omci_rsp rsp;
	T.wlen = 0;
	for (u32 s = first; s < last; s++) {
		sect_bytes(s, b);
		memcpy(T.win + T.wlen, b, 31);
		T.wlen += 31;
	}
	sect_bytes(last - 1u, b);
	if (section(inst, true, (u8)(last - 1u - first), b, 31, &rsp) != OMCI_MR_OK && rsp.clen == 0)
		return 0xff;
	return rsp.clen ? rsp.content[0] : 0xff;
}
static u32 nwindows(void) { return ((IMG_SIZE + 30u) / 31u + WIN - 1u) / WIN; }

/* ================================================================================ the full download (DRIVER) */
static void t_swdl_pretend_full(void)
{
	u8 rsp[OMCI_FRAME_MAX], c[32], sha[32];
	struct omci_msg r;
	struct omcid_swdl_status st;
	struct omcid_swdl_pretend p;
	struct sha256 h;
	u8 sync;
	bool all0 = true;
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	sync = mib_data_sync_get(&g_mib);
	expect(d7(1)[14] == 0 && d7(1)[15] == 0 && d7(1)[16] == 1 && memcmp(d7(1), "REAL-IMAGE1-V0", 14) == 0,
	       "swdl boot: 7/1 = the real image1 (valid, not active, not committed)");
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	expect(sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r) > 0 && r.content[0] == 0 && r.content[1] == WIN - 1u,
	       "swdl start: [0, window 31] (stock2's echo)");
	expect(T.ntm == 1 && T.tm_last, "swdl start: the driver's download test mode switched on once (baseline)");
	expect(T.nbegin == 1 && T.cap_open, "swdl start: the RAM capture begun (40000 kB available >= 3 kB + 8 MiB)");
	expect(d7(1)[16] == 0 && mib_data_sync_get(&g_mib) == (u8)(sync + 1u), "swdl start: RAM is_valid 0, data sync bumped");
	for (u32 w = 0; w < nwindows(); w++)
		all0 = all0 && driver_window(1, w) == 0;
	expect(all0 && T.nwin == nwindows(), "swdl windows: every AR=1 section read the driver's window and answered 0");
	expect(T.caplen == IMG_SIZE && memcmp(T.cap, g_img, IMG_SIZE) == 0,
	       "swdl capture: EVERY image byte captured, in order, the last window's padding dropped");
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 6,
	       "swdl end: CRC + size right -> [6] (stock2's busy while it stores, 0x4235c4)");
	expect(d7(1)[16] == 1 && memcmp(d7(1), PUSHED_VER, 14) == 0 && d7(1)[14] == 0 && d7(1)[15] == 0,
	       "swdl end: 7/1 valid with the image's version (size-142, stock2 0x440e04), not active, not committed");
	expect(T.nkept == 1 && !T.cap_open, "swdl end: the capture kept");
	omcid_swimage_dl_status(&st);
	sha256_init(&h);
	sha256_update(&h, g_img, IMG_SIZE);
	sha256_final(&h, sha);
	expect(st.outcome == OMCID_SWDL_OUT_OK && st.kept && str_eq(st.path, OMCID_SWDL_CAPTURE_FILE) && st.received == IMG_SIZE &&
	       st.crc_known && st.crc_olt == st.crc_ours && st.have_sha && memcmp(st.sha256, sha, 32) == 0 &&
	       st.have_hdr && st.hdr[29] == 5 && st.have_tail && memcmp(st.version, PUSHED_VER, 14) == 0 &&
	       memcmp(st.tail24, FIELD24, 24) == 0 && st.source == OMCID_SWDL_SRC_DRIVER && st.windows == nwindows() &&
	       st.bad_windows == 0, "swdl record: outcome stored, kept, CRC, SHA-256, header, version, 24-B field, source driver");
	expect(strstr(T.last, "END") && strstr(T.last, "PUSHED-V9.8.7X") && strstr(T.last, "never installed"),
	       "swdl log: the End line names the version and says never installed");
	expect(st.fw.format == OMCID_FWVER_FMT_UIMAGE && st.fw.source == OMCID_FWVER_SRC_UIMAGE_TRAILER && st.have_version &&
	       st.fw.why == 0 && !st.fw.cramfs && T.nread == 0 && strstr(T.last, "uImage \"OLT-PUSHED-TEST\" arch 5"),
	       "swdl reader: a MIPS uImage = stock2's reader alone (the trailer's version), the capture never read back");
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 0, "swdl end re-sent: [0] (state 3 -> 0, 0x4234c8)");
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 1, "swdl end once more: [1] (idle)");
	/* Activate: pretended */
	sync = mib_data_sync_get(&g_mib);
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0, "swdl activate: [0] (stock2's success arm)");
	expect(d7(1)[15] == 1 && d7(0)[15] == 0 && d7(1)[14] == 0 && d7(0)[14] == 1 && mib_data_sync_get(&g_mib) == (u8)(sync + 1u),
	       "swdl activate: RAM is_active flips to 7/1, committed unchanged until the reboot, data sync bumped (0x423360-0x4233b4)");
	expect(T.nsave == 1 && omcid_swdl_pretend_parse(T.saved, T.savedlen, &p) == 0 && p.active == 1 && p.committed == 1 &&
	       p.over == 2u && memcmp(p.ver[1], PUSHED_VER, 14) == 0 && p.size[1] == IMG_SIZE && memcmp(p.sha256[1], sha, 32) == 0 &&
	       p.basis_active == 0 && p.basis_committed == 0 && p.basis_valid[0] == 1 && p.basis_valid[1] == 1 &&
	       memcmp(p.basis_ver[1], "REAL-IMAGE1-V0", 14) == 0, "swdl activate: the pretence saved — image 1 running + committed "
	       "(the vendor's activate commits, 0x4417a6), the OLT's version, the real basis");
	expect(T.nrereg == 1 && T.rereg_ms == 10000u, "swdl activate: ONE re-registration asked for, 10 s later (the vendor's reboot)");
	/* Commit: pretended */
	expect(sw_x(OMCI_ACT_SW_COMMIT, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0 && d7(1)[14] == 1 && d7(0)[14] == 0,
	       "swdl commit: [0], RAM is_committed flips to 7/1 (0x423214-0x42324e)");
	expect(T.nsave == 2 && omcid_swdl_pretend_parse(T.saved, T.savedlen, &p) == 0 && p.committed == 1 && p.active == 1,
	       "swdl commit: the pretence saved again (committed 1)");
	expect(T.nrereg == 1, "swdl commit: no re-registration");
	expect_guard("swdl full download + activate + commit");
	done();

	/* the "reboot": the next omcid start loads the pretence */
	setup(OMCID_SWDL_PRETEND, 40000);
	expect(d7(1) && d7(1)[15] == 1 && d7(1)[14] == 1 && d7(1)[16] == 1 && memcmp(d7(1), PUSHED_VER, 14) == 0,
	       "swdl after the re-registration: 7/1 = the OLT's image, running, committed, valid");
	expect(d7(0) && d7(0)[15] == 0 && d7(0)[14] == 0 && d7(0)[16] == 1 && memcmp(d7(0), "REAL-IMAGE0-V1", 14) == 0,
	       "swdl after the re-registration: 7/0 = the real image0, neither running nor committed (the unit still runs it)");
	{
		u8 v[14], cm, ac, va;
		expect(omcid_swimage_real_values(0, v, &cm, &ac, &va) && ac == 1 && cm == 1 && memcmp(v, "REAL-IMAGE0-V1", 14) == 0,
		       "swdl: the REAL values are kept beside the pretence (image0 runs, committed)");
	}
	/* Start on the pretended-active image: refused (3), as on the vendor's unit */
	start_c(c, 31, IMG_SIZE);
	expect(sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r) > 0 && r.content[0] == 3, "swdl: a Start on the pretended-running image -> [3]");
	expect_guard("swdl reload");
	done();

	/* a REAL change since (a sysupgrade: image0's version moved): the pretence is dropped, the file removed */
	setup(OMCID_SWDL_PRETEND, 40000);
	done();
	{
		bool file = T.have_file;
		expect(file, "swdl: (the file is still there before the change)");
	}
	T.ndel = 0;
	{
		/* re-run the boot with a different real image0 version */
		struct omcid_equip_hooks hh;
		setup(OMCID_SWDL_PRETEND, 40000);
		done();
		env_put("image0_version", "UPGRADED-REAL1");
		omcid_swimage_config_reset();
		memset(&hh, 0, sizeof hh);
		hh.env_get = t_env_get;
		omcid_equip_hooks_set(&hh);
		{
			struct omcid_swimage_hooks sh;
			memset(&sh, 0, sizeof sh);
			sh.proc_mtd = t_mtd; sh.pretend_load = t_load; sh.pretend_save = t_save;
			omcid_swimage_hooks_set(&sh);
		}
		{
			u8 v[14], cm, ac, va;
			(void)omcid_swimage_boot_read();
			expect(T.ndel == 1 && !T.have_file && omcid_swimage_boot_values(1, v, &cm, &ac, &va) && ac == 0 && cm == 0 &&
			       memcmp(v, "REAL-IMAGE1-V0", 14) == 0, "swdl: a real change under the pretence drops it (file removed)");
		}
		done();
	}
}

/* REFUSE mode with a stored pretence: ignored (the real values), the file kept for a return to PRETEND */
static void t_swdl_refuse_ignores_pretence(void)
{
	struct omcid_swdl_pretend p;
	strbuf sb;
	memset(&p, 0, sizeof p);
	p.valid = true; p.active = 1; p.committed = 1; p.over = 2;
	memcpy(p.ver[1], PUSHED_VER, 14);
	p.basis_valid[0] = p.basis_valid[1] = 1;
	memcpy(p.basis_ver[0], "REAL-IMAGE0-V1", 14);
	memcpy(p.basis_ver[1], "REAL-IMAGE1-V0", 14);
	sb_init(&sb, T.saved, sizeof T.saved);
	omcid_swdl_pretend_render(&p, &sb);
	T.savedlen = sb.len;
	T.have_file = true;
	setup(OMCID_SWDL_REFUSE, 40000);
	expect(d7(1)[15] == 0 && d7(1)[14] == 0 && memcmp(d7(1), "REAL-IMAGE1-V0", 14) == 0 && T.ndel == 0 && T.have_file,
	       "swdl refuse: a stored pretence is ignored (real values) and kept");
	setup(OMCID_SWDL_PRETEND, 40000);
	expect(d7(1)[15] == 1 && memcmp(d7(1), PUSHED_VER, 14) == 0, "swdl pretend: the same file is in force");
	done();
	T.have_file = false;
}

/* ================================================================================ window refusals, AR=0, extended */
static void t_swdl_windows(void)
{
	u8 rsp[OMCI_FRAME_MAX], c[32], b[31];
	struct omci_msg r;
	struct omci_rsp orsp;
	struct omcid_swdl_status st;
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	/*@ window 0: the driver published NOTHING (a lost section latched its failure, W425 §5.1) -> 1, nothing taken */
	sect_bytes(WIN - 1u, b);
	T.wlen = 0;
	expect(section(1, true, (u8)(WIN - 1u), b, 31, &orsp) == OMCI_MR_PROC_ERR && orsp.content[0] == 1 && T.caplen == 0,
	       "swdl window: empty driver window -> [1] (stock2 0x440c3e), nothing taken: the OLT re-sends it");
	/* a STALE window (the previous buffer: its last section is not this one) -> 1 */
	memset(T.win, 0xA5, 62);
	T.wlen = 62;
	expect(section(1, true, (u8)(WIN - 1u), b, 31, &orsp) == OMCI_MR_PROC_ERR && T.caplen == 0,
	       "swdl window: a window whose last section is not this one -> [1] (OMCID-FIX swdl capture)");
	T.wlen = -2;
	expect(section(1, true, (u8)(WIN - 1u), b, 31, &orsp) == OMCI_MR_PROC_ERR, "swdl window: unreadable -> [1] (stock2's fopen failure)");
	/* the OLT re-sends window 0, now right */
	expect(driver_window(1, 0) == 0 && T.caplen == WIN * 31u, "swdl window: the re-sent window is taken once");
	/* an AR = 0 section of window 1 reaches omcid (the driver's test mode is off): no reply, switched to the messages */
	sect_bytes(WIN, b);
	expect(section(1, false, 0, b, 31, &orsp) == OMCI_RESULT_NO_REPLY && orsp.clen == 0 && T.caplen == WIN * 31u + 31u,
	       "swdl AR=0 reaching omcid: no reply, its bytes taken from the message");
	omcid_swimage_dl_status(&st);
	expect(st.source == OMCID_SWDL_SRC_MESSAGE && st.bad_windows == 3, "swdl: the source switched to the messages; 3 windows refused");
	for (u32 s = WIN + 1u; s < (IMG_SIZE + 30u) / 31u; s++) {
		bool ar = (s + 1u) % WIN == 0 || s + 1u == (IMG_SIZE + 30u) / 31u;
		sect_bytes(s, b);
		(void)section(1, ar, (u8)(s % WIN), b, 31, &orsp);
	}
	expect(T.caplen == IMG_SIZE && memcmp(T.cap, g_img, IMG_SIZE) == 0, "swdl mixed driver + messages: every byte, once, in order");
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 6 && d7(1)[16] == 1, "swdl mixed: End [6], valid");
	expect_guard("swdl windows");
	done();
}

static u32 mk_ext(u8 *buf, u16 tci, u8 mt, u16 inst, const u8 *content, u16 clen)
{
	u32 crc;
	set_be16(buf, tci);
	buf[2] = mt;
	buf[3] = OMCI_DEV_EXTENDED;
	set_be16(buf + 4, 7);
	set_be16(buf + 6, inst);
	set_be16(buf + 8, clen);
	if (clen)
		memcpy(buf + 10, content, clen);
	crc = crc32_aal5(buf, 10u + clen);
	buf[10 + clen] = (u8)(crc >> 24); buf[11 + clen] = (u8)(crc >> 16);
	buf[12 + clen] = (u8)(crc >> 8);  buf[13 + clen] = (u8)crc;
	return 14u + clen;
}

static void t_swdl_extended(void)
{
	u8 q[OMCI_FRAME_MAX], rsp[OMCI_FRAME_MAX], c[32], s[1 + 1000];
	struct omci_msg r, m;
	u32 off = 0;
	u8 secno = 0;
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	start_c(c, 1, IMG_SIZE);
	{
		u32 n = mk_ext(q, 1, OMCI_ACT_SW_DL_START | OMCI_MT_AR, 1, c, 5);
		int len = msg_handle(&g_ctx, &g_mib, q, n, rsp, OMCI_FRAME_MAX);
		expect(len > 0 && omci_parse(rsp, (u32)len, &r) == 0 && r.content[0] == 0 && r.content[1] == 4,
		       "swdl ext start: [0, 4] (window forced 4, 0x42387e)");
	}
	expect(T.ntm == 1 && !T.tm_last, "swdl ext start: the driver's test mode switched OFF (its accumulator is baseline-only)");
	while (off < IMG_SIZE) {
		u32 n = IMG_SIZE - off < 1000u ? IMG_SIZE - off : 1000u;
		bool ar = off + n == IMG_SIZE || secno == 3;
		u32 fl;
		s[0] = secno;
		memcpy(s + 1, g_img + off, n);
		fl = mk_ext(q, (u16)(2 + off), (u8)(OMCI_ACT_SW_DL_SECTION | (ar ? OMCI_MT_AR : 0)), 1, s, (u16)(1u + n));
		(void)omci_parse(q, fl, &m);
		{
			struct omci_rsp orsp;
			struct me *me = mib_me_find(&g_mib, 7, 1);
			omci_rsp_start(&orsp, &m);
			(void)me->cls->actions[OMCI_ACT_SW_DL_SECTION](&g_ctx, &g_mib, me, &m, &orsp);
		}
		off += n;
		secno = (u8)((secno + 1u) % 4u);
	}
	expect(T.caplen == IMG_SIZE && memcmp(T.cap, g_img, IMG_SIZE) == 0 && T.nwin == 0,
	       "swdl ext: every byte from the messages (1000-byte sections), the driver's window never read");
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
	{
		u32 n = mk_ext(q, 9, OMCI_ACT_SW_DL_END | OMCI_MT_AR, 1, c, 8);
		int len = msg_handle(&g_ctx, &g_mib, q, n, rsp, OMCI_FRAME_MAX);
		expect(len > 0 && omci_parse(rsp, (u32)len, &r) == 0 && r.content_len == 2 && r.content[0] == 6 && d7(1)[16] == 1,
		       "swdl ext end: len 2 [6], 7/1 valid");
	}
	/* the next baseline Start switches the test mode back on */
	start_c(c, 31, IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 0, c, 5, rsp, &r);   /* image 0 is active: 3, nothing changes */
	expect(T.ntm == 1, "swdl: a refused Start sets no test mode");
	(void)sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r);       /* stored -> idle */
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	expect(T.ntm == 2 && T.tm_last, "swdl: a baseline Start after an extended one switches the test mode back ON");
	expect_guard("swdl extended");
	done();
}

/* ================================================================================ failures */
static void t_swdl_errors(void)
{
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	struct omcid_swdl_status st;
	u8 before[OMCID_SWIMAGE_DATA_SIZE], sync;
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	/*@ W1451 FWB, OMCID-FIX(swdl any size): a declared size past 16 MiB (a 46 MB HWNP push) is accepted — [0, window] — and the
	 * memory rule only refuses the COPY (40,000 kB available) */
	(void)before; (void)sync;
	start_c(c, 31, 46u * 1024u * 1024u);
	expect(sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r) > 0 && r.content[0] == 0 && r.content[1] == 31 && T.nbegin == 0,
	       "swdl any size: a 46 MiB Start -> [0, window], the copy refused by the memory rule, not the download");
	omcid_swimage_dl_status(&st);
	expect(st.declared == 46u * 1024u * 1024u && st.capture == OMCID_SWDL_CAP_NOT_KEPT && st.capture_reason == OMCID_SWDL_WHY_ADMISSION,
	       "swdl any size: recorded as a download, its copy not kept (admission)");
	/* bad CRC: [1], the capture removed */
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	for (u32 w = 0; w < nwindows(); w++)
		(void)driver_window(1, w);
	end_c(c, crc32_aal5(g_img, IMG_SIZE) ^ 0x10u, IMG_SIZE);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 1 && T.nkept == 0 && T.caplen == 0,
	       "swdl bad CRC: [1], the capture removed (not kept)");
	omcid_swimage_dl_status(&st);
	expect(st.outcome == OMCID_SWDL_OUT_CRC && !st.kept && strstr(st.not_kept, "CRC") && st.crc_olt != st.crc_ours,
	       "swdl bad CRC: recorded (outcome, why, both CRCs)");
	expect(strstr(T.last, "CRC mismatch") != NULL, "swdl bad CRC: logged");
	/* wrong size */
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	for (u32 w = 0; w < nwindows(); w++)
		(void)driver_window(1, w);
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE + 1u);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 1, "swdl wrong size: [1]");
	omcid_swimage_dl_status(&st);
	expect(st.outcome == OMCID_SWDL_OUT_SIZE, "swdl wrong size: recorded");
	/*@ not a uImage (W1451 FWB, OMCID-FIX(swdl stored whatever the format)): the CRC and the size decide — End [6], then [0]; 7/1
	 * valid with the version it had; the bytes KEPT for the user (stock2's store refused it, 0x440d88: End [6] then [1]) */
	g_img[0] = 0x12;
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	for (u32 w = 0; w < nwindows(); w++)
		(void)driver_window(1, w);
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 6 && d7(1)[16] == 1 && T.nkept == 1,
	       "swdl not a uImage: End [6], 7/1 valid (stored, version unknown), the bytes kept");
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 0, "swdl not a uImage: re-sent End [0]");
	omcid_swimage_dl_status(&st);
	expect(st.outcome == OMCID_SWDL_OUT_OK && st.kept && !st.have_version, "swdl not a uImage: recorded stored, kept, no version");
	/* wrong arch */
	make_image();
	g_img[29] = 2;
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	for (u32 w = 0; w < nwindows(); w++)
		(void)driver_window(1, w);
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 6 && d7(1)[16] == 1 &&
	       strstr(T.last, "version unknown"), "swdl wrong arch: [6], stored, version unknown, logged (stock2 0x440dc2 refused it)");
	/* Activate / Commit while downloading: [6] */
	make_image();
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 6 &&
	       sw_x(OMCI_ACT_SW_COMMIT, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 6, "swdl activate / commit while downloading: [6]");
	expect(T.nsave == 0 && T.nrereg == 0, "swdl: no failed path saved a pretence or asked for a re-registration");
	expect_guard("swdl errors");
	done();
}

/*@ ================================================================================ the End's version readers
 * (OMCID-FIX(swdl cramfs version)): every check named "swdl reader" (test/cli_mutants.py) */
static void cramfs_image(bool big)
{
	struct fwt_opt o;
	memset(&o, 0, sizeof o);
	o.big = big;
	memset(g_img, 0, sizeof g_img);
	expect(fwt_build(g_img, sizeof g_img, &o, NULL, NULL) > 0, "swdl reader: (the synthetic cramfs fits the test image)");
	memcpy(g_img + 2000, CANARY, sizeof CANARY - 1u);      /* past the filesystem: the document must never echo it */
}
static u8 push(u16 inst)
{
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, inst, c, 5, rsp, &r);
	for (u32 w = 0; w < nwindows(); w++)
		(void)driver_window(inst, w);
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
	return sw_x(OMCI_ACT_SW_DL_END, inst, c, 8, rsp, &r) > 0 ? r.content[0] : 0xff;
}
static u8 end_again(u16 inst)
{
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
	return sw_x(OMCI_ACT_SW_DL_END, inst, c, 8, rsp, &r) > 0 ? r.content[0] : 0xff;
}
static void t_swdl_reader(void)
{
	static char doc[OMCID_OLTREQ_DOC];
	u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	struct omcid_swdl_status st;
	struct omcid_swdl_pretend p;
	strbuf sb;
	u8 want[14];
	memset(want, 0, sizeof want);
	memcpy(want, FWT_SWVER, 14);
	/* a big-endian cramfs (the CIG / Nokia-ALU push of the tester report): stored with its SWVER, as a uImage would be */
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	cramfs_image(true);
	expect(push(1) == 6 && d7(1)[16] == 1 && memcmp(d7(1), want, 14) == 0 && T.nkept == 1,
	       "swdl reader: a cramfs push -> End [6], 7/1 valid with /etc/sys.cfg's SWVER, the bytes kept");
	omcid_swimage_dl_status(&st);
	expect(st.outcome == OMCID_SWDL_OUT_OK && st.have_version && st.fw.format == OMCID_FWVER_FMT_CRAMFS &&
	       st.fw.source == OMCID_FWVER_SRC_CRAMFS_SYSCFG && st.fw.big_endian && st.fw.offset == 0 && T.nread == 0 &&
	       memcmp(st.version, want, 14) == 0, "swdl reader: recorded stored, format cramfs, the version from sys.cfg, "
	       "read AS IT ARRIVED — the kept copy never read back (W850)");
	expect(strstr(T.last, "cramfs (big-endian at 0)") && strstr(T.last, FWT_SWVER) && strstr(T.last, "never installed") &&
	       strstr(T.last, "read as it arrived") && strstr(T.last, "kept in RAM"),
	       "swdl reader: the End line names the cramfs, its SWVER, where it was read; never installed");
	expect(end_again(1) == 0, "swdl reader: the re-sent End -> [0] (stored)");
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0 && T.nsave == 1 &&
	       omcid_swdl_pretend_parse(T.saved, T.savedlen, &p) == 0 && p.over == 2u && memcmp(p.ver[1], want, 14) == 0 &&
	       T.nrereg == 1, "swdl reader: Activate [0], the pretence saved with the cramfs's version, a re-registration asked for");
	sb_init(&sb, doc, sizeof doc);
	omcid_oltreq_render(&sb, 1, 2);
	expect(sb_ok(&sb) && strstr(doc, "\"image_format\":\"cramfs\",\"version_source\":\"cramfs_sys_cfg\",\"version_why\":null,"
					   "\"cramfs\":{\"offset\":0,\"endian\":\"big\",\"fs_size\":") &&
	       strstr(doc, "\"version\":\"" FWT_SWVER "\"") && !strstr(doc, CANARY),
	       "swdl reader: the document — format, source, the superblock, the version; never a body byte");
	expect_guard("swdl reader cramfs");
	done();
	/* little-endian, on instance 0 */
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	cramfs_image(false);
	{
		struct me *me0 = mib_me_find(&g_mib, 7, 0);
		me0->data[14] = me0->data[15] = 0;                      /* image 0 neither committed nor active: a Start may target it */
	}
	expect(push(0) == 6 && d7(0)[16] == 1 && memcmp(d7(0), want, 14) == 0, "swdl reader: a little-endian cramfs -> stored");
	done();
	/*@ NOT KEPT (the memory rule refused the capture at the Start): OMCID-FIX(swdl stream version) — the version is read as the
	 * bytes arrive, so the OLT gets the answers of a kept capture (until W850: End 6 then 1, Activate 3, the version lost) */
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 1);
	cramfs_image(true);
	expect(push(1) == 6 && d7(1)[16] == 1 && memcmp(d7(1), want, 14) == 0 && end_again(1) == 0 && T.nread == 0 &&
	       T.nbegin == 0 && T.nkept == 0,
	       "swdl reader: a cramfs NOT kept -> End [6], 7/1 valid with its SWVER, re-sent End [0]; nothing captured, nothing read back");
	omcid_swimage_dl_status(&st);
	expect(st.outcome == OMCID_SWDL_OUT_OK && st.have_version && !st.kept && st.capture == OMCID_SWDL_CAP_NOT_KEPT &&
	       st.capture_reason == OMCID_SWDL_WHY_ADMISSION && st.fw.format == OMCID_FWVER_FMT_CRAMFS &&
	       st.fw.source == OMCID_FWVER_SRC_CRAMFS_SYSCFG && memcmp(st.version, want, 14) == 0 &&
	       strstr(T.last, "read as it arrived") && strstr(T.last, "not kept"),
	       "swdl reader: recorded stored with the version, capture not kept (memory_admission), logged");
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0 && T.nsave == 1 &&
	       omcid_swdl_pretend_parse(T.saved, T.savedlen, &p) == 0 && p.over == 2u && memcmp(p.ver[1], want, 14) == 0 &&
	       T.nrereg == 1, "swdl reader: not kept -> Activate [0], the pretence saved with the cramfs's version, a re-registration");
	expect_guard("swdl reader not kept");
	done();
	/* the stream taken over: a Start on instance 0 while instance 1 downloads takes the ONE stream and the ONE capture; instance
	 * 1's End then has neither -> stock2's refusal, why not_kept, the format from its first bytes */
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	cramfs_image(true);
	{
		u8 c[32];
		struct me *me0 = mib_me_find(&g_mib, 7, 0);
		start_c(c, (u8)(WIN - 1u), IMG_SIZE);
		(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
		(void)driver_window(1, 0);
		me0->data[14] = me0->data[15] = 0;
		(void)sw_x(OMCI_ACT_SW_DL_START, 0, c, 5, rsp, &r);
		for (u32 w = 1; w < nwindows(); w++)
			(void)driver_window(1, w);
		end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
		expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 6 && d7(1)[16] == 1 && T.nread == 0,
		       "swdl reader: the stream taken over by another instance's Start -> End [6], STORED (W1451: the CRC decides)");
		omcid_swimage_dl_status(&st);
		expect(st.fw.format == OMCID_FWVER_FMT_CRAMFS && st.fw.why == OMCID_FWVER_WHY_NOT_KEPT && !st.have_version &&
		       end_again(1) == 0, "swdl reader: ... neither the stream nor a copy: why not_kept, a cramfs by its first bytes; "
		       "re-sent End [0], version unknown");
	}
	done();
	/* unknown format, kept: stock2's refusal; the document says why */
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	g_img[0] = 0x12;
	{
		u8 prev[14];
		memcpy(prev, d7(1), 14);
		expect(push(1) == 6 && d7(1)[16] == 1 && memcmp(d7(1), prev, 14) == 0 && end_again(1) == 0 && T.nkept == 1,
		       "swdl reader: an unknown format -> [6], STORED with the version it had (W1451), re-sent [0], kept");
	}
	omcid_swimage_dl_status(&st);
	expect(st.outcome == OMCID_SWDL_OUT_OK && st.fw.format == OMCID_FWVER_FMT_UNKNOWN && st.fw.why == OMCID_FWVER_WHY_NO_FORMAT &&
	       !st.have_version && T.nread == 0 && strstr(T.last, "version unknown") && strstr(T.last, "format unknown (first bytes 12"),
	       "swdl reader: recorded unknown / no_known_format (decided on the stream: the copy not read back)");
	sb_init(&sb, doc, sizeof doc);
	omcid_oltreq_render(&sb, 1, 2);
	expect(strstr(doc, "\"image_format\":\"unknown\",\"version_source\":null,\"version_why\":\"no_known_format\",\"cramfs\":null,"
			 "\"version\":null") != NULL, "swdl reader: the document of an unknown image (no version shown)");
	done();
	/* a malformed cramfs (its sys.cfg block's zlib header broken), and a capture that cannot be read back */
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	cramfs_image(true);
	{
		u32 ino, tab;
		struct fwt_opt o;
		memset(&o, 0, sizeof o);
		o.big = true;
		(void)fwt_build(g_img, sizeof g_img, &o, &ino, &tab);
		g_img[tab + 4] = 0x79;
	}
	expect(push(1) == 6 && d7(1)[16] == 1, "swdl reader: a malformed cramfs -> [6], stored (W1451: the CRC decides)");
	omcid_swimage_dl_status(&st);
	expect(st.fw.format == OMCID_FWVER_FMT_CRAMFS && st.fw.why == OMCID_FWVER_WHY_SYSCFG_BAD && st.outcome == OMCID_SWDL_OUT_OK &&
	       !st.have_version, "swdl reader: recorded cramfs / sys_cfg_unreadable, stored, version unknown");
	done();
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	cramfs_image(true);
	T.read_rc = -5;
	expect(push(1) == 6 && d7(1)[16] == 1 && memcmp(d7(1), want, 14) == 0 && T.nread == 0,
	       "swdl reader: the kept copy unreadable -> stored all the same (read as it arrived; the copy not needed)");
	omcid_swimage_dl_status(&st);
	expect(st.have_version && st.fw.why == 0 && st.outcome == OMCID_SWDL_OUT_OK, "swdl reader: recorded stored");
	expect_guard("swdl reader refusals");
	done();
}

/* ================================================================================ the memory rule */
/*@ the memory rule (omcid_swimage.h; TASKS #622 follow-up 2026-10-15, re-based by TASKS #636 / W832 on src/common/omng_mem.h):
 * ADMISSION at the Start (MemAvailable >= declared size + the reserve, in bytes), PRESSURE RELEASE on omcid's tick (a read at
 * most every poll period P while a capture file exists; under the floor F the FILE goes, the record stays, nothing re-admits).
 * Every time and level below is relative to the three constants. Every check is named "swdl memrule" (test/cli_mutants.py) */
static void full_windows(u32 from)
{
	for (u32 w = from; w < nwindows(); w++)
		(void)driver_window(1, w);
}
static void t_swdl_memory(void)
{
	u8 rsp[OMCI_FRAME_MAX], c[32], sha[32];
	struct omci_msg r;
	struct omcid_swdl_status st;
	struct sha256 h;
	const long MEM = (long)OMCID_SWDL_MEM_ADMIT_KB + 808;         /* kB: the reserve + 808 kB */
	const u32 EXACT = (u32)((u64)MEM * 1024u - (u64)OMCID_SWDL_MEM_ADMIT_KB * 1024u);   /* 827,392: size + the reserve == MEM */
	const u64 P = OMCID_SWDL_MEM_POLL_MS;
	const long F = (long)OMCID_SWDL_MEM_DROP_KB;
	char n[160], memtxt[48];
	/* the levels are the unit's (omng_mem.h), not omcid's own: the floor the logger gives memory back under, the reserve
	 * it keeps the unit's rest level at (pon_watch.c's copies: tools/mem_budget_check.py) */ /*@ W832 */
	expect(OMCID_SWDL_MEM_DROP_KB == OMNG_MEM_FLOOR_KB && OMCID_SWDL_MEM_ADMIT_KB == OMNG_MEM_FLOOR_KB + OMCID_SWDL_MEM_MARGIN_KB &&
	       OMCID_SWDL_MEM_DROP_KB >= 9104u && OMCID_SWDL_MEM_ADMIT_KB > OMCID_SWDL_MEM_DROP_KB &&
	       (u64)24128u * 1024u >= 6042032u + (u64)OMCID_SWDL_MEM_ADMIT_KB * 1024u,
	       "swdl memrule levels: drop at the unit's floor, admit at an image + the floor + a margin (W1451: simone's 6 MB push at "
	       "24,128 kB is kept)");
	snprintf(memtxt, sizeof memtxt, "MemAvailable %ld kB", MEM);
	T.have_file = false;
	make_image();
	sha256_init(&h);
	sha256_update(&h, g_img, IMG_SIZE);
	sha256_final(&h, sha);
	/* ---- ADMISSION: the declared size 1 byte under, at and over MemAvailable - 8 MiB */
	for (int d = -1; d <= 1; d++) {
		setup(OMCID_SWDL_PRETEND, MEM);
		start_c(c, (u8)(WIN - 1u), (u32)((s64)EXACT + d));
		(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
		omcid_swimage_dl_status(&st);
		snprintf(n, sizeof n, "swdl memrule admission: size + the reserve %s MemAvailable -> %s, the reading recorded",
			    d < 0 ? "1 byte under" : d == 0 ? "exactly" : "1 byte over", d <= 0 ? "captured" : "not kept (memory_admission)");
		expect(r.content[0] == 0 && T.nmem == 1 && st.capture_mem_kb == (s32)MEM &&
		       (d <= 0 ? T.nbegin == 1 && st.capture == OMCID_SWDL_CAP_WRITING && st.capture_reason == OMCID_SWDL_WHY_NONE
			       : T.nbegin == 0 && !st.kept && st.capture == OMCID_SWDL_CAP_NOT_KEPT &&
				 st.capture_reason == OMCID_SWDL_WHY_ADMISSION && strstr(st.not_kept, memtxt) != NULL), n);
		done();
	}
	/* not admitted: still counted, CRC'd, hashed, stored for ME 7 */
	setup(OMCID_SWDL_PRETEND, (long)OMCID_SWDL_MEM_ADMIT_KB);      /* 3000 B + the reserve > the reserve */
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	full_windows(0);
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 6 && d7(1)[16] == 1 &&
	       memcmp(d7(1), PUSHED_VER, 14) == 0, "swdl memrule admission: not kept, still stored for ME 7 (End [6], the version)");
	omcid_swimage_dl_status(&st);
	expect(st.outcome == OMCID_SWDL_OUT_OK && !st.kept && st.capture == OMCID_SWDL_CAP_NOT_KEPT && st.have_sha &&
	       memcmp(st.sha256, sha, 32) == 0 && st.received == IMG_SIZE && T.nbegin == 0,
	       "swdl memrule admission: the record has the SHA-256 and the size without the file");
	omcid_swimage_tick(P);
	omcid_swimage_tick(100u * P);
	expect(T.nmem == 1, "swdl memrule tick: no capture file -> no MemAvailable read");
	done();
	/*@ ---- W857 (TASKS #643): THE LOGGER GIVES BACK FIRST. The first reading is short by 2,000 kB; omcid asks the logger for the
	 * shortfall and decides on the reading AFTER it answered */
	g_yield_on = true;
	{
		const u32 SZ = EXACT + 2000u * 1024u;                     /* size + the reserve = MEM + 2,000 kB */
		const struct { long has, rc; bool kept; const char *what; } yc[] = {
			{ 2500, 0, true, "the logger gives back 2,000 of its 2,500 kB -> admitted on the reading after, captured" },
			{ 1999, 0, false, "the logger holds only 1,999 kB -> even that is not enough: not kept, the reason says what it gave" },
			{ 0, -ESRCH, false, "the logger was killed mid-request (or none runs) -> not kept, decided on a fresh reading" },
			{ 0, -ETIMEDOUT, false, "the logger does not answer within the bound -> not kept, decided on a fresh reading" },
		};
		for (u32 k = 0; k < ARRAY_LEN(yc); k++) {
			setup(OMCID_SWDL_PRETEND, MEM);
			T.yield_has = yc[k].has;
			T.yield_rc = yc[k].rc;
			start_c(c, (u8)(WIN - 1u), SZ);
			(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
			omcid_swimage_dl_status(&st);
			long after = MEM + (yc[k].rc < 0 ? 0 : (yc[k].has < 2000 ? yc[k].has : 2000));
			snprintf(n, sizeof n, "swdl memrule logger: %s", yc[k].what);
			bool ok = r.content[0] == 0 && T.nyield == 1 && T.yield_asked == 2000u && T.nmem == 2 && st.capture_mem_kb == (s32)after;
			if (yc[k].kept)
				ok = ok && T.nbegin == 1 && st.capture == OMCID_SWDL_CAP_WRITING && strstr(T.last, "the logger gave back 2000 kB first");
			else if (yc[k].rc == 0) {
				snprintf(memtxt, sizeof memtxt, "after the logger gave %ld kB", yc[k].has);
				ok = ok && T.nbegin == 0 && st.capture_reason == OMCID_SWDL_WHY_ADMISSION && strstr(st.not_kept, memtxt);
			} else
				ok = ok && T.nbegin == 0 && st.capture_reason == OMCID_SWDL_WHY_ADMISSION && !strstr(st.not_kept, "logger");
			expect(ok, n);
			done();
		}
		/* enough without the logger: it is never asked; an unreadable MemAvailable: never asked either */
		setup(OMCID_SWDL_PRETEND, MEM + 2000);
		T.yield_has = 5000;
		start_c(c, (u8)(WIN - 1u), SZ);
		(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
		omcid_swimage_dl_status(&st);
		bool ok1 = T.nyield == 0 && T.nbegin == 1 && T.nmem == 1 && !strstr(T.last, "logger");
		done();
		setup(OMCID_SWDL_PRETEND, -1);
		T.yield_has = 5000;
		start_c(c, (u8)(WIN - 1u), SZ);
		(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
		omcid_swimage_dl_status(&st);
		expect(ok1 && T.nyield == 0 && T.nbegin == 0 && st.capture_reason == OMCID_SWDL_WHY_MEM_UNKNOWN,
		       "swdl memrule logger: MemAvailable already enough, or unreadable -> the logger is never asked");
		done();
	}
	g_yield_on = false;
	/* MemAvailable unknown at the Start: not kept, memory_unknown, no reading */
	setup(OMCID_SWDL_PRETEND, -1);
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	omcid_swimage_dl_status(&st);
	expect(T.nbegin == 0 && st.capture_reason == OMCID_SWDL_WHY_MEM_UNKNOWN && st.capture_mem_kb == -1 &&
	       strstr(st.not_kept, "unknown") != NULL, "swdl memrule admission: MemAvailable unknown -> not kept");
	done();

	/* ---- PRESSURE mid-download: the rate, the floor's edge, the drop, no re-admission, the record kept */
	setup(OMCID_SWDL_PRETEND, 40000);
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	(void)driver_window(1, 0);
	omcid_swimage_tick(100u * P);                                 /* schedules the first read for + P */
	T.mem = F;                                                    /* exactly the floor: not under */
	omcid_swimage_tick(100u * P + P / 5u);
	omcid_swimage_tick(101u * P - 1u);
	expect(T.nmem == 1, "swdl memrule tick: no read before the poll period (only the Start's admission read)");
	omcid_swimage_tick(101u * P);
	omcid_swimage_dl_status(&st);
	expect(T.nmem == 2 && T.cap_open && st.capture == OMCID_SWDL_CAP_WRITING,
	       "swdl memrule pressure: MemAvailable exactly at the floor is not under it -> the capture stays");
	T.mem = F - 1;
	omcid_swimage_tick(101u * P + P / 5u);
	omcid_swimage_tick(102u * P - 1u);
	expect(T.nmem == 2 && T.cap_open, "swdl memrule tick: at most one read every poll period");
	omcid_swimage_tick(102u * P);
	omcid_swimage_dl_status(&st);
	snprintf(memtxt, sizeof memtxt, "MemAvailable %ld kB < %ld kB", F - 1, F);
	expect(T.nmem == 3 && !T.cap_open && T.caplen == 0 && !st.kept && st.path[0] == 0 && st.capture == OMCID_SWDL_CAP_DROPPED &&
	       st.capture_reason == OMCID_SWDL_WHY_PRESSURE && st.capture_mem_kb == (s32)(F - 1) && strstr(T.last, "DROPPED") != NULL &&
	       strstr(T.last, memtxt) != NULL,
	       "swdl memrule pressure: 1 kB under the floor mid-download -> the file removed, dropped / memory_pressure / the reading, "
	       "one plain line with the reading and the floor");
	T.mem = 40000;                                                /* memory comes back: nothing re-admits */
	for (u32 w = 1; w < nwindows(); w++) {
		(void)driver_window(1, w);
		omcid_swimage_tick(102u * P + P * (w + 1u));
	}
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 6, "swdl memrule pressure: the download still completes");
	omcid_swimage_dl_status(&st);
	expect(T.nbegin == 1 && T.caplen == 0 && !T.cap_open && T.nkept == 0 && !st.kept && st.capture == OMCID_SWDL_CAP_DROPPED,
	       "swdl memrule pressure: a dropped capture never comes back in that download");
	expect(st.outcome == OMCID_SWDL_OUT_OK && st.received == IMG_SIZE && st.crc_known && st.crc_ours == st.crc_olt &&
	       st.have_sha && memcmp(st.sha256, sha, 32) == 0 && st.have_tail && memcmp(st.version, PUSHED_VER, 14) == 0 &&
	       st.capture_reason == OMCID_SWDL_WHY_PRESSURE,
	       "swdl memrule pressure: the record kept (size, CRC, SHA-256, version) after the drop");
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0 && T.nsave == 1,
	       "swdl memrule pressure: the pretence does not need the bytes (Activate [0], saved)");
	expect_guard("swdl memrule pressure");
	done();

	/* ---- PRESSURE after completion: the complete file goes, the record stays; a failed removal is retried */
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	full_windows(0);
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r);
	omcid_swimage_dl_status(&st);
	expect(st.kept && st.capture == OMCID_SWDL_CAP_KEPT && T.have_bin && T.caplen == IMG_SIZE,
	       "swdl memrule complete: kept in RAM after End");
	omcid_swimage_tick(0u);
	T.mem = 5000;
	T.drop_rc = -EIO;
	omcid_swimage_tick(P);
	omcid_swimage_dl_status(&st);
	expect(T.ndrop == 1 && st.capture == OMCID_SWDL_CAP_KEPT && T.have_bin,
	       "swdl memrule complete: a removal that fails leaves it recorded as kept");
	T.drop_rc = 0;
	omcid_swimage_tick(2u * P - 1u);
	expect(T.ndrop == 1, "swdl memrule complete: the retry waits the poll period");
	omcid_swimage_tick(2u * P);
	omcid_swimage_dl_status(&st);
	expect(T.ndrop == 2 && !T.have_bin && !st.kept && st.path[0] == 0 && st.capture == OMCID_SWDL_CAP_DROPPED &&
	       st.capture_reason == OMCID_SWDL_WHY_PRESSURE && st.capture_mem_kb == 5000,
	       "swdl memrule complete: 5000 kB -> the complete image removed, dropped / memory_pressure / 5000");
	expect(st.have_sha && memcmp(st.sha256, sha, 32) == 0 && st.outcome == OMCID_SWDL_OUT_OK && st.received == IMG_SIZE &&
	       st.have_hdr && st.have_tail, "swdl memrule complete: the record kept (SHA-256, size, header, version) after the drop");
	omcid_swimage_tick(3u * P);
	omcid_swimage_tick(12u * P);
	expect(T.ndrop == 2 && T.nmem == 3, "swdl memrule complete: nothing read or removed once the file is gone");
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0,
	       "swdl memrule complete: Activate after the drop still [0] (the pretence)");
	done();
	/* the complete file removed by hand (rpcd olt_fw_image_delete) before the pressure: "removed", not "dropped" */
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	full_windows(0);
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r);
	T.have_bin = false;
	omcid_swimage_tick(0u);
	T.mem = 100;
	omcid_swimage_tick(P);
	omcid_swimage_dl_status(&st);
	expect(T.ndrop == 1 && st.capture == OMCID_SWDL_CAP_REMOVED && st.capture_reason == OMCID_SWDL_WHY_NONE && !st.kept,
	       "swdl memrule complete: a file already gone reads removed, not memory_pressure");
	done();
	/* MemAvailable unreadable on the tick: the capture stays */
	setup(OMCID_SWDL_PRETEND, 40000);
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	omcid_swimage_tick(0u);
	T.mem = -1;
	omcid_swimage_tick(P);
	expect(T.nmem == 2 && T.cap_open, "swdl memrule tick: an unreadable MemAvailable keeps the capture");
	done();
	/* a capture-file write failure (tmpfs full) stops keeping: capture_error */
	setup(OMCID_SWDL_PRETEND, 40000);
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	T.write_rc = -28;
	(void)driver_window(1, 0);
	omcid_swimage_dl_status(&st);
	expect(!st.kept && strstr(st.not_kept, "could not be written") && st.capture == OMCID_SWDL_CAP_NOT_KEPT &&
	       st.capture_reason == OMCID_SWDL_WHY_ERROR, "swdl: a capture write failure stops keeping it (capture_error)");
	expect_guard("swdl memory");
	done();
}

/* ================================================================================ timeout, MIB reset */
static void t_swdl_timeout_reset(void)
{
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	struct omcid_swdl_status st;
	u32 state = 9;
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	(void)driver_window(1, 0);
	T.clock += (u64)OMCID_SWIMAGE_TIMEOUT_MS * 1000u;
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 3 && omcid_swimage_dl_state(1, &state, NULL, NULL) &&
	       state == 0, "swdl timeout: 15 minutes -> idle (Activate [3])");
	omcid_swimage_dl_status(&st);
	expect(st.outcome == OMCID_SWDL_OUT_TIMEOUT && !T.cap_open && T.caplen == 0 && !st.kept, "swdl timeout: the capture freed");
	/* MIB reset mid-download */
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	(void)driver_window(1, 0);
	expect(xfer(&g_ctx, &g_mib, 0x0710, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0, rsp, &r) == 0 && r.content[0] == 0, "swdl: MIB reset [0]");
	omcid_swimage_dl_status(&st);
	expect(st.outcome == OMCID_SWDL_OUT_ABORTED && !T.cap_open && T.caplen == 0 && omcid_swimage_dl_state(1, &state, NULL, NULL) &&
	       state == 0, "swdl MIB reset mid-download: aborted cleanly, the capture freed, idle");
	/* the MIB reset re-runs other groups' inits (the EEPROM / UNI seams): only the swimage seams are asserted after it */
	T.nsfp = T.nuni = 0;
	g_cap.total = g_cap.n = 0;
	(void)mib_me_create(&g_mib, 7, 0, NULL);
	(void)mib_me_create(&g_mib, 7, 1, NULL);
	/* a stored download, then a MIB reset: the kept file stays (no cap_end), ME 7 back to the boot values */
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	for (u32 w = 0; w < nwindows(); w++)
		(void)driver_window(1, w);
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r);
	{
		u32 nend = T.nend;
		(void)xfer(&g_ctx, &g_mib, 0x0711, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0, rsp, &r);
		T.nsfp = T.nuni = 0;
		g_cap.total = g_cap.n = 0;
		(void)mib_me_create(&g_mib, 7, 0, NULL);
		(void)mib_me_create(&g_mib, 7, 1, NULL);
		expect(T.nend == nend && T.nkept == 1 && d7(1)[16] == 1 && memcmp(d7(1), "REAL-IMAGE1-V0", 14) == 0,
		       "swdl MIB reset after a stored image: the file stays, ME 7 serves the boot values (stock2's static copies)");
	}
	expect_guard("swdl timeout / reset");
	done();
}

/* ================================================================================ the record */
static void t_swdl_record(void)
{
	char out[OMCID_OLTREQ_TEXT];
	struct omcid_swdl_pretend p, q;
	char buf[1024];
	strbuf sb;
	static const u8 cmd[25] = { 'l', 's', ' ', '\\', 0x7f, 0x00, 'x', 0, 0 };
	expect(omcid_oltreq_escape(cmd, 25, out, sizeof out) == 14 && str_eq(out, "ls \\\\\\x7f\\x00x"),
	       "oltreq escape: backslash doubled, \\xHH for the rest, inner NUL kept, trailing NULs trimmed");
	expect(omcid_oltreq_escape(cmd, 25, out, 6) == 5 && str_eq(out, "ls \\\\"), "oltreq escape: cut, never mid-escape");
	/* the write allowlist */
	expect(omcid_swdl_path_ok(OMCID_SWDL_CAPTURE_PART) && omcid_swdl_path_ok(OMCID_SWDL_CAPTURE_FILE) &&
	       omcid_swdl_path_ok(OMCID_SWDL_STATE_PATH) && omcid_swdl_path_ok(OMCID_OLTREQ_PATH) &&
	       omcid_swdl_path_ok(OMCID_OLTREQ_PATH ".tmp") && omcid_swdl_path_ok(OMCID_YIELD_REQ) &&
	       omcid_swdl_path_ok(OMCID_YIELD_TMP) && omcid_swdl_path_ok(OMCID_YIELD_ACK) &&
	       !omcid_swdl_path_ok("/var/run/omci-ng/olt_fw.instances"),   /* its reader (omci_ngd's rules) is gone */ /*@ W1099 */
	       "oltreq allowlist: the capture, the state, the documents, the memory request to the logger (W857)");
	{
		static const char *const no[] = { "/dev/mtd2", "/dev/mtdblock3", "/dev/mtd1", "/overlay/upper/etc/x", "/etc/config/gpon",
						  "/tmp/olt_fw/../../dev/mtd2", "/tmp/olt_fw/olt_image.bin/x", "/tmp/image1.img",
						  "/proc/sys/kernel/sysrq", "/var/run/pon_watch.yield/other.req",
						  "/var/run/pon_watch.yield/../pon_watch.lock", "/var/run/pon_watch.lock", "", NULL };
		bool any = false;
		for (u32 i = 0; no[i]; i++)
			any = any || omcid_swdl_path_ok(no[i]);
		expect(!any && !omcid_swdl_path_ok(NULL), "oltreq allowlist: no flash, no /overlay, no config, no traversal, no NULL");
	}
	/* the pretence file round trip + refusals */
	memset(&p, 0, sizeof p);
	p.valid = true; p.active = 1; p.committed = 0; p.over = 3; p.size[0] = 7; p.size[1] = 0xffffffffu;
	memcpy(p.ver[0], "AAAAAAAAAAAAAA", 14);
	memcpy(p.ver[1], "BBBBBBBBBBBBB\x01", 14);
	p.sha256[1][31] = 0xee;
	p.since_wall_s = 1760000000ull;
	p.basis_active = 1; p.basis_committed = 1; p.basis_valid[1] = 1;
	memcpy(p.basis_ver[1], "CCCCCCCCCCCCCC", 14);
	sb_init(&sb, buf, sizeof buf);
	omcid_swdl_pretend_render(&p, &sb);
	expect(sb_ok(&sb) && omcid_swdl_pretend_parse(buf, sb.len, &q) == 0 && memcmp(&p, &q, sizeof p) == 0,
	       "pretence file: render -> parse round trip");
	expect(omcid_swdl_pretend_parse("omci-ng olt_fw.state 2\nactive=1\n", 32, &q) < 0 && !q.valid, "pretence file: a version-2 header refused");
	{
		char b2[1024];
		u32 n = sb.len;
		memcpy(b2, buf, n);
		memcpy(strstr(b2, "active=1"), "active=2", 8);
		expect(omcid_swdl_pretend_parse(b2, n, &q) < 0, "pretence file: active=2 refused (a slot is 0 or 1)");
		memcpy(b2, buf, n);
		memcpy(strstr(b2, "ver0=41"), "ver0=4G", 7);
		expect(omcid_swdl_pretend_parse(b2, n, &q) < 0, "pretence file: a non-hex byte refused");
		expect(omcid_swdl_pretend_parse(buf, 40, &q) < 0, "pretence file: a cut file (keys missing) refused");
	}
}

/* the document: keys, never the image body (the canary), and — on the host with OMCID_STATUS_JSON — the fixture for
 * status_check.py (`make test-omcid-status`, a test-status-json producer) */
/*@ W1451 FWC: a reader that takes everything (the document's stream members) */
static long doc_send(void *u, int fd, const void *p, u32 n) { (void)u; (void)fd; (void)p; return (long)n; }
static void t_swdl_document(void)
{
	static char doc[OMCID_OLTREQ_DOC];
	static const char rep[] = "target=tcp://192.0.2.1:9000 state=done bytes=3000 error=-";
	u8 rsp[OMCI_FRAME_MAX], c[32], rf[4 + sizeof rep];
	struct omci_msg r;
	strbuf sb;
	int slot;
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	slot = omcid_swstream_attach(-5);           /*@ W1451 FWC: a reader attached before the Start (its sends: doc_send) */
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	for (u32 w = 0; w < nwindows(); w++)
		(void)driver_window(1, w);
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
	(void)sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r);
	expect(omcid_swstream_flush(slot, doc_send, NULL) == 1, "oltreq document: (the reader got every byte and the End)");
	omng_oltimg_hdr(rf, OMNG_OLTIMG_REPORT, sizeof rep - 1u);
	memcpy(rf + 4, rep, sizeof rep - 1u);
	omcid_swstream_input(slot, rf, 4u + sizeof rep - 1u);   /* the sink's report */
	(void)sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r);
	(void)sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r);
	(void)sw_x(OMCI_ACT_SW_COMMIT, 1, NULL, 0, rsp, &r);
	/* an ME 158 command too (the misc group's Set records it) */
	(void)mib_me_create(&g_mib, 158, 0, NULL);
	set_be16(c, 0x4000);
	memcpy(c + 2, "display version", 15);
	memset(c + 17, 0, 15);
	(void)xfer(&g_ctx, &g_mib, 0x0790, OMCI_ACT_SET, 158, 0, c, 27, rsp, &r);
	/*@ TASKS #632 N2.3: a remote-control write (P0 records it: omcid_sys_trig.c omio_pol_rx_fact), with the OLT's vendor id */
	(void)omcid_oltreq_rc(65437, 1, OMCI_ACT_SET, (const u8 *)"HWTC");
	sb_init(&sb, doc, sizeof doc);
	omcid_oltreq_render(&sb, 42, 1042);
	expect(sb_ok(&sb) && sb.len > 0 && doc[sb.len - 1] == '\n', "oltreq document: rendered, one line ending in \\n");
	expect(strstr(doc, "{\"schema\":\"omci-ng/1\",\"tool\":\"olt_requests\"") && strstr(doc, "\"olt_requests\":{\"counts\":") &&
	       strstr(doc, "\"uptime_s\":42,\"updated_s\":1042}"), "oltreq document: the envelope (STATUS_SCHEMA §3: omcid's "
	       "uptime, then CLOCK_MONOTONIC)");
	expect(strstr(doc, "\"sw_download_starts\":1") && strstr(doc, "\"sw_activates\":1") && strstr(doc, "\"sw_commits\":1") &&
	       strstr(doc, "\"sw_kept\":1") && strstr(doc, "\"remote_debug_commands\":1"), "oltreq document: the counts");
	expect(strstr(doc, "\"state\":\"idle\"") && strstr(doc, "\"outcome\":\"stored\"") && strstr(doc, "\"kept\":true") &&
	       strstr(doc, "\"path\":\"/tmp/olt_fw/olt_image.bin\"") && strstr(doc, "\"version\":\"PUSHED-V9.8.7X\"") &&
	       strstr(doc, "\"magic_ok\":true") && strstr(doc, "\"name\":\"OLT-PUSHED-TEST\"") &&
	       strstr(doc, "\"crc_ok\":true"), "oltreq document: the download (stored, kept, path, version, uImage)");
	expect(strstr(doc, "\"image_format\":\"uimage\",\"version_source\":\"uimage_trailer\",\"version_why\":null,"
			 "\"cramfs\":null,\"version\":\"PUSHED-V9.8.7X\"") != NULL,
	       "swdl reader: the document of a uImage (format, source, no cramfs)");
	expect(strstr(doc, "\"pretend\":{\"active\":true,\"running\":1,\"committed\":1,\"images\":[{\"instance\":1,"
			 "\"version\":\"PUSHED-V9.8.7X\"") != NULL, "oltreq document: the pretence");
	expect(strstr(doc, "\"command\":\"display version\"") && strstr(doc, "\"executed\":false"),
	       "oltreq document: the ME 158 command, executed false");
	expect(strstr(doc, "\"remote_control\":{\"watching\":true,\"dropped\":0,\"items\":[{\"class\":65437,\"instance\":1,") != NULL,
	       "oltreq document: the remote-control write");
	expect(!strstr(doc, CANARY), "oltreq document: never an image byte outside the header / version trailer (canary)");
	expect(strstr(doc, "\"tail24\":\"FIELD24-ABCDEFGHIJKLMNOP\",\"version_derived\":false,\"release\":null,\"first_bytes\":\"27051956\","
			 "\"kept_as\":\"ram_and_stream\",\"stream\":{\"readers\":1,\"state\":\"complete\",\"bytes\":3000,"
			 "\"truncated_why\":null,\"truncated_at\":null},\"sink\":{\"target\":\"tcp://192.0.2.1:9000\",\"state\":\"done\","
			 "\"bytes\":3000,\"error\":null}") != NULL,
	       "oltreq document (W1451 FWC): version_derived / release / first_bytes, kept_as, the stream, the sink's report");
#if !defined(__mips__)
	{
		const char *dir = getenv("OMCID_STATUS_JSON");
		if (dir && *dir) {
			char path[512];
			FILE *f;
			snprintf(path, sizeof path, "%s/olt_requests", dir);
			(void)mkdir(path, 0755);
			snprintf(path, sizeof path, "%s/olt_requests/olt_requests.json", dir);
			f = fopen(path, "wb");
			expect(f && fwrite(doc, 1, sb.len, f) == sb.len, "oltreq document: written for status_check.py");
			if (f)
				fclose(f);
			snprintf(path, sizeof path, "%s/olt_requests/olt_requests.canaries", dir);
			f = fopen(path, "wb");
			if (f) {
				fputs(CANARY "\n", f);
				fclose(f);
			}
		}
	}
#endif
	expect_guard("swdl document");
	done();
}

OMCID_UTEST(t_swdl_pretend_full);
OMCID_UTEST(t_swdl_refuse_ignores_pretence);
OMCID_UTEST(t_swdl_windows);
OMCID_UTEST(t_swdl_extended);
OMCID_UTEST(t_swdl_errors);
OMCID_UTEST(t_swdl_reader);
OMCID_UTEST(t_swdl_memory);
OMCID_UTEST(t_swdl_timeout_reset);
OMCID_UTEST(t_swdl_record);
OMCID_UTEST(t_swdl_document);

/*@ ================================================================================ TASKS #621: the configured version
 * (omcid_config.h "the identity", gpon.onu.omcid_version / omcid_version2, else the base's samples) is what a Get, the MIB upload and the
 * pipe's reads PRESENT as attr 1 — laid over a copy, so the RAM version a Start invalidates and a store sets is unchanged —
 * except on an instance whose RAM holds an OLT-pushed version (the rules' olt_image hold, software-version-image*). */
static const u8 *presented7(u16 inst)
{
	static u8 data[OMCID_ME_DATA_MAX];
	struct me *me = mib_me_find(&g_mib, 7, inst);
	if (!me)
		return NULL;
	omcid_me_data_read(&g_ctx, &g_mib, me, data);
	return data;
}

/* the version a baseline MIB upload carries for ME 7 instance inst (NULL: not uploaded) */
static const u8 *uploaded7(u16 inst)
{
	static u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u8 c[2];
	u32 n;
	if (xfer(&g_ctx, &g_mib, 0x0710, OMCI_ACT_MIB_UPLOAD, 2, 0, NULL, 0, rsp, &r) != 0)
		return NULL;
	n = (u32)r.content[0] << 8 | r.content[1];
	for (u32 i = 0; i < n; i++) {
		c[0] = (u8)(i >> 8);
		c[1] = (u8)i;
		if (xfer(&g_ctx, &g_mib, (u16)(0x0711 + i), OMCI_ACT_MIB_UPLOAD_NEXT, 2, 0, c, 2, rsp, &r) != 0)
			return NULL;
		if (get_be16(r.content) == 7 && get_be16(r.content + 2) == inst && (get_be16(r.content + 4) & 0x8000u))
			return r.content + 6;
	}
	return NULL;
}

static bool zeros14(const u8 *p)
{
	for (u32 i = 0; i < 14; i++)
		if (p[i])
			return false;
	return true;
}

static void t_swdl_ident_presented(void)
{
	static struct omcid_ident id;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	const u8 *u;
	bool all0 = true;
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	memset(&id, 0, sizeof id);
	id.on = true;
	id.tm = -1;
	id.sw_set[0] = id.sw_set[1] = true;
	memcpy(id.sw[0], "CFG-V0\0\0\0\0\0\0\0\0", 14);
	memcpy(id.sw[1], "CFG-V1\0\0\0\0\0\0\0\0", 14);
	omcid_ident_set(&id);
	set_be16(c, 0x8000);
	expect(sw_x(OMCI_ACT_GET, 1, c, 2, rsp, &r) > 0 && r.content[0] == 0 && !memcmp(r.content + 3, "CFG-V1\0", 7),
	       "ident sw: a Get of 7/1 attr 1 = the configured version");
	expect(!memcmp(d7(1), "REAL-IMAGE1-V0", 14), "ident sw: the RAM version stays the env's (presented, not stored)");
	expect(!memcmp(presented7(0), "CFG-V0\0", 7), "ident sw: the pipe's read presents it (7/0)");
	/* a Start invalidates the RAM version: the configured one is still presented (no OLT version there yet) */
	start_c(c, (u8)(WIN - 1u), IMG_SIZE);
	expect(sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r) > 0 && r.content[0] == 0 && zeros14(d7(1)),
	       "ident sw: Start -> the RAM version zeroed");
	expect(!memcmp(presented7(1), "CFG-V1\0", 7), "ident sw: after a Start the configured version is still presented");
	for (u32 w = 0; w < nwindows(); w++)
		all0 = all0 && driver_window(1, w) == 0;
	end_c(c, crc32_aal5(g_img, IMG_SIZE), IMG_SIZE);
	expect(all0 && sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 6 &&
	       !memcmp(d7(1), PUSHED_VER, 14), "ident sw: the download stored (the OLT's version in RAM)");
	set_be16(c, 0x8000);
	expect(sw_x(OMCI_ACT_GET, 1, c, 2, rsp, &r) > 0 && !memcmp(r.content + 3, PUSHED_VER, 14),
	       "ident sw: an instance holding an OLT-pushed version presents IT (the rules' olt_image hold)");
	u = uploaded7(1);
	expect(u && !memcmp(u, PUSHED_VER, 14), "ident sw: ... in the MIB upload too");
	u = uploaded7(0);
	expect(u && !memcmp(u, "CFG-V0\0", 7) && !memcmp(presented7(0), "CFG-V0\0", 7),
	       "ident sw: the other instance keeps the configured version (the MIB upload, the pipe)");
	id.sw_set[0] = false;
	expect(!memcmp(presented7(0), "REAL-IMAGE0-V1", 14), "ident sw: not configured -> the env's version (stock2's)");
	omcid_ident_set(NULL);
	done();
}
OMCID_UTEST(t_swdl_ident_presented);

/*@ W1327, the user's rule (2026-11-16): a value the owner set himself always wins; the profile in force (chosen by the identity
 * or by the owner) gives only the DEFAULT. Here the default is a profile's ME 7 picture (sw_images, TASKS #736) — the shipped
 * FGW6's: image 0 fourteen bytes of its RAM, valid, neither; image 1 3HDMSW00000000 committed + active. With no typed version the
 * OLT reads the picture; with the owner's typed version (omcid_config.c omcid_cfg_sw_text: gpon.onu.omcid_version, image 1 too
 * unless omcid_version2) it reads the OWNER's text on both images — a Get, and the data the upload's copy and the pipe read —
 * while the picture's flags stay (no option holds a flag). Whether the profile came by the identity or by name is the resolver's (omcid_test_resolve.c
 * t_persona_resolve_owner_wins): the ME 7 code reads only the identity in force. Checks named "persona precedence me7"
 * (cli_mutants.py persona_precedence_me7_picture_wins). */
static void t_persona_precedence_me7(void)
{
	static struct omcid_ident id;
	static const u8 RAM0[14] = { 0x00, 0x54, 0xed, 0xa6, 0x20, 0xdc, 0xff, 0xae, 0x20, 0xdc, 0xff, 0xae, 0x06, 0x00 };
	const struct omcid_persona *f = omcid_persona_find("fgw6");
	u8 rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	bool g0, g1;
	if (!f || (omcid_persona_picture(f) ? 2u : 0u) != 2u) {
		expect(0, "persona precedence me7: the shipped FGW6 carries its ME 7 picture");
		return;
	}
	omcid_ident_set(NULL);
	omcid_test_persona_set(f);
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	expect(!memcmp(presented7(0), RAM0, 14) && !memcmp(presented7(1), "3HDMSW00000000", 14) && d7(0) && d7(1) &&
	       d7(0)[14] == 0 && d7(0)[15] == 0 && d7(0)[16] == 1 && d7(1)[14] == 1 && d7(1)[15] == 1 && d7(1)[16] == 1,
	       "persona precedence me7: nothing typed — the profile's picture is the default (versions and flags)");
	done();
	/* the owner's typed version, the identity in force from the start (the daemon sets it before the MIB build) */
	memset(&id, 0, sizeof id);
	id.on = true;
	id.tm = -1;
	id.sw_set[0] = id.sw_set[1] = true;
	memcpy(id.sw[0], "OWNER-SW-V1\0\0\0", 14);
	memcpy(id.sw[1], "OWNER-SW-V1\0\0\0", 14);
	omcid_ident_set(&id);
	setup(OMCID_SWDL_PRETEND, 40000);
	set_be16(c, 0x8000);
	g0 = sw_x(OMCI_ACT_GET, 0, c, 2, rsp, &r) > 0 && r.content[0] == 0 && !memcmp(r.content + 3, "OWNER-SW-V1\0", 12);
	g1 = sw_x(OMCI_ACT_GET, 1, c, 2, rsp, &r) > 0 && r.content[0] == 0 && !memcmp(r.content + 3, "OWNER-SW-V1\0", 12);
	expect(g0 && g1, "persona precedence me7: the owner's typed version wins over the profile's picture — a Get of 7/0 and 7/1 "
	       "attribute 1");
	/* (the MIB upload's copy, the pipe and an attribute read go through omcid_me_data_read: presented7) */
	expect(!memcmp(presented7(0), "OWNER-SW-V1\0", 12) && !memcmp(presented7(1), "OWNER-SW-V1\0", 12),
	       "persona precedence me7: ... and in the data every other reader takes (the upload's copy, the pipe), both images");
	expect(d7(0) && d7(1) && d7(0)[14] == 0 && d7(0)[15] == 0 && d7(0)[16] == 1 && d7(1)[14] == 1 && d7(1)[15] == 1 &&
	       d7(1)[16] == 1, "persona precedence me7: the picture's flags stay the profile's (no option holds a flag)");
	omcid_ident_set(NULL);
	omcid_test_persona_set(NULL);
	done();
}
OMCID_UTEST(t_persona_precedence_me7);

/*@ ================================================================================ W1334 §5.6 (part O2): THE OWNER'S ME 7 CELLS
 * "The owner's value always wins" ON THE WIRE (the coordinator's ruling on part O2's STOP 2): a custom profile's ME 7 cells — the
 * three flags 7.I.2-4, the product code 7.I.5 (and the hash 7.I.6) — are what ME 7 presents, through THE CELL LOOP (omcid_persona.c
 * omcid_persona_swimage / _swcells read its answer, as the identity's other cells are read), over the model's; a flag the owner
 * does not state is the model's picture's, else the unit's own. The flags are the values ME 7 STARTS with at the MIB build: the
 * download's state machine (an OLT's Activate / Commit, the pretence) moves them afterwards exactly as it moves the model's. The
 * configuration is RESOLVED (omcid_cfg_resolve over UCI pairs, the shipped library) and set in force as the daemon sets it.
 * Checks named "persona owner me7" (cli_mutants.py) */
struct okv { const char *k, *v; };
static const struct okv *g_okv;
static long o_uci(void *u, const char *path, char *out, u32 cap)
{
	(void)u;
	for (const struct okv *p = g_okv; p && p->k; p++)
		if (str_eq(p->k, path))
			return (long)strlcpy(out, p->v, cap);
	return -1;
}
static int o_env(void *u, const char *name, char *out, u32 cap)
{
	(void)u;
	(void)name;
	(void)out;
	(void)cap;
	return -16;
}
static bool o_file(void *u, const char *path)
{
	(void)u;
	return !strncmp(path, "/etc/mibs/", 10);
}
static struct omcid_cfg g_oc;
/* resolve the UCI pairs and set the result in force (omcid_main.c: the profile and the identity before the MIB build) */
static bool o_run(const struct okv *uci)
{
	struct omcid_cfg_io io = { NULL, o_uci, o_env, o_file, NULL, 0 };
	g_okv = uci;
	omcid_cfg_resolve(&g_oc, 0, &io);
	omcid_profile_set(&g_oc.prof);
	omcid_ident_set(&g_oc.id);
	return true;
}
/* ME 7 instance inst's flags as the OLT Gets them (attributes 2-4: committed, active, valid), packed c << 8 | a << 4 | v; ~0 = no
 * answer */
static u32 get_flags(u16 inst)
{
	u8 rsp[OMCI_FRAME_MAX], c[2];
	struct omci_msg r;
	set_be16(c, 0x7000);
	if (sw_x(OMCI_ACT_GET, inst, c, 2, rsp, &r) <= 0 || r.content[0] != 0)
		return ~0u;
	return (u32)r.content[3] << 8 | (u32)r.content[4] << 4 | r.content[5];
}
/* one OLT sequence on image 0 (the slot the unit does not run): its download (End: [6] while it stores, then [0]), Activate,
 * Commit — the flags (Get) of both images after each step into f[6] */
static bool o_sequence(u32 f[6])
{
	u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	bool ok = push(0) == 6 && end_again(0) == 0;
	f[0] = get_flags(0);
	f[1] = get_flags(1);
	ok = ok && sw_x(OMCI_ACT_SW_ACTIVATE, 0, NULL, 0, rsp, &r) > 0 && r.content[0] == 0;
	f[2] = get_flags(0);
	f[3] = get_flags(1);
	ok = ok && sw_x(OMCI_ACT_SW_COMMIT, 0, NULL, 0, rsp, &r) > 0 && r.content[0] == 0;
	f[4] = get_flags(0);
	f[5] = get_flags(1);
	return ok;
}

static void t_persona_owner_me7(void)
{
#define OEND { NULL, NULL }
	/* the FGW6 by name: its picture — image 0 valid, neither; image 1 committed + active + valid */
	static const struct okv model[] = { { "gpon.onu.persona", "fgw6" }, OEND };
	/* a custom profile on it: image 0 NOT valid (the model says valid), the active flags stated as the model's (C3: same, kept) */
	static const struct okv own[] = { { "gpon.onu.persona", "u_me7" }, { "gpon.u_me7", "profile" }, { "gpon.u_me7.base", "fgw6" },
					  { "gpon.u_me7.cell", "7.0.4=0 7.0.3=0 7.1.3=1" }, OEND };
	/* a custom profile with no model (no picture): two flags of its own, the rest the unit's own (image 0 runs, committed) */
	static const struct okv gen[] = { { "gpon.onu.persona", "u_me7" }, { "gpon.u_me7", "profile" },
					  { "gpon.u_me7.base", "generic" }, { "gpon.u_me7.cell", "7.0.3=0 7.1.3=1" }, OEND };
	u32 fa[6], fb[6];
	bool sa, sb;
	if (!omcid_persona_find("fgw6")) {
		expect(0, "persona owner me7: the shipped FGW6 is in the library");
		return;
	}
	T.have_file = false;
	g_runs1 = true;   /* (the unit really runs image 1: image 0 is the slot an OLT may download into) */
	/* (A) no owner's cell: the model's picture, then the sequence */
	o_run(model);
	setup(OMCID_SWDL_PRETEND, 40000);
	expect(get_flags(0) == 0x001 && get_flags(1) == 0x111, "persona owner me7: no owner's cell — the model's picture (7/0 valid; "
	       "7/1 committed, active, valid)");
	sa = o_sequence(fa);
	done();
	/* (B) the owner's cells over the model's picture */
	T.have_file = false;
	o_run(own);
	expect(omcid_prof_from(&g_oc.prof, "sw_valid_0") == OMCID_BY_PROFILE && omcid_prof_from(&g_oc.prof, "sw_active_1") == OMCID_BY_PROFILE &&
	       omcid_prof_from(&g_oc.prof, "sw_committed_1") == OMCID_BY_MODEL && g_oc.prof.cells.n == 3,
	       "persona owner me7: (the resolve) the three items in force from the custom profile, the committed flags the model's");
	setup(OMCID_SWDL_PRETEND, 40000);
	expect(get_flags(0) == 0x000 && get_flags(1) == 0x111,
	       "persona owner me7: the owner's flags are what ME 7 starts with — a Get of 7/0 and 7/1 attributes 2-4 (image 0 not "
	       "valid, the owner's over the model's; the rest the model's picture)");
	sb = o_sequence(fb);
	expect(sa && sb && fa[0] == 0x001 && fa[1] == 0x111 && fb[0] == fa[0] && fb[1] == fa[1],
	       "persona owner me7: the download into image 0 makes it valid as it does over the model's picture — the owner's "
	       "stated 7.0.4 = 0 moved by the End, as any flag");
	expect(fa[2] == 0x011 && fa[3] == 0x101 && fb[2] == fa[2] && fb[3] == fa[3],
	       "persona owner me7: the OLT's Activate of image 0 moves the active flags as it does over the model's picture — the "
	       "owner's stated 7.0.3 = 0 and 7.1.3 = 1 moved by the state machine");
	expect(fa[4] == 0x111 && fa[5] == 0x001 && fb[4] == fa[4] && fb[5] == fa[5],
	       "persona owner me7: after the Commit of image 0 both runs end in the same picture — the owner's cell is the start, "
	       "never laid again over what the download changed");
	done();
	/* (C) no model: the owner's two flags, the unit's own for the rest (the real slots: image 0 runs, committed) */
	g_runs1 = false;
	T.have_file = false;
	o_run(gen);
	setup(OMCID_SWDL_PRETEND, 40000);
	expect(get_flags(0) == 0x101 && get_flags(1) == 0x011,
	       "persona owner me7: with no model the owner's flags (7/0 not active, 7/1 active) over the unit's own (7/0 committed, "
	       "both valid)");
	done();
	omcid_ident_set(NULL);
	omcid_test_persona_set(NULL);
#undef OEND
}
OMCID_UTEST(t_persona_owner_me7);

/*@ ... and the product code (7.I.5), which only a class with attribute 5 presents: the G-010G-R's DERIVED ME 7 (the OEM's
 * attribute appended to stock2's four, W1342) — the owner's over the model's on image 0, the owner's where the model states none
 * on image 1. Its daemon MIB built from its own text with the resolved configuration in force, the OLT's Get */
static void t_persona_owner_me7_cells(void)
{
	static const struct okv own[] = { { "gpon.onu.persona", "u_pc" }, { "gpon.u_pc", "profile" }, { "gpon.u_pc.base", "g010g_r" },
					  { "gpon.u_pc.cell", "7.0.5=OWNER\\x20PC\\x200 7.1.5=OWNER\\x20PC\\x201" }, { NULL, NULL } };
	static const struct okv model[] = { { "gpon.onu.persona", "g010g_r" }, { NULL, NULL } };
	const struct omcid_persona *p = omcid_persona_find("g010g_r");
	u8 rsp[OMCI_FRAME_MAX], c[2], want0[25], want1[25];
	struct omci_msg r;
	bool g0, g1;
	if (!p || !p->mib) {
		expect(0, "persona owner me7: the shipped G-010G-R and its MIB text are in the library");
		return;
	}
	memset(want0, 0, sizeof want0);
	memset(want1, 0, sizeof want1);
	memcpy(want0, "OWNER PC 0", 10);
	memcpy(want1, "OWNER PC 1", 10);
	set_be16(c, 0x0800);
	o_run(own);
	if (!omcid_test_cli_env_text(p->mib, p->mib_len, 160u)) {
		expect(0, "persona owner me7: the G-010G-R daemon MIB builds from its text");
		omcid_test_persona_set(NULL);
		return;
	}
	(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
	g0 = xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), 0x3480, OMCI_ACT_GET, 7, 0, c, 2, rsp, &r) == 0 && r.content[0] == 0 &&
	     !memcmp(r.content + 3, want0, 25);
	g1 = xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), 0x3481, OMCI_ACT_GET, 7, 1, c, 2, rsp, &r) == 0 && r.content[0] == 0 &&
	     !memcmp(r.content + 3, want1, 25);
	expect(g0 && g1, "persona owner me7: the custom profile's product codes are what the OLT Gets — ME 7 #0 attribute 5 the "
	       "owner's over the model's \"CXC 173 3067/1 R1A\", #1 the owner's where the model states none");
	omcid_test_cli_env_end();
	/* the control: the model alone presents its own (as t_persona_shown) */
	o_run(model);
	if (omcid_test_cli_env_text(p->mib, p->mib_len, 160u)) {
		(void)omcid_mib_origin(omcid_test_cli_mib(), OMCID_ORIGIN_OLT);
		g0 = xfer(omcid_test_cli_ctx(), omcid_test_cli_mib(), 0x3482, OMCI_ACT_GET, 7, 0, c, 2, rsp, &r) == 0 &&
		     r.content[0] == 0 && !memcmp(r.content + 3, "CXC 173 3067/1 R1A", 18);
		expect(g0, "persona owner me7: no owner's cell — ME 7 #0 attribute 5 the model's");
		omcid_test_cli_env_end();
	}
	omcid_ident_set(NULL);
	omcid_test_persona_set(NULL);
}
OMCID_UTEST(t_persona_owner_me7_cells);

/*@ ================================================================================ W868: the OLT activates a REAL slot
 * (sudo's CIG / Nokia-family OLT, 2026-10-22: port_scoping/tester_logs/2026-10-22_sudo_cig/, a4_specs/W868_sudo_activate_loop.md).
 * The unit runs image 1 (committed_image 1); image 0 holds no OLT download but PRESENTS the OLT's planned version (on r657 the
 * configured omcid_version, TASKS #621; since OMCID-FIX(identity active image) an identity version makes image 0 the running one,
 * so the test's start is the module's own picture: the boot loader's versions, own_setup below). The OLT reads ME 7 in the MIB upload and activates image 0 — "a real slot" for the pretence, which
 * records the slots alone (over = 0). A real ONU reboots into image 0 and reports it running and (stock2's activate also writes
 * committed_image, 0x4417a6) committed; the pretence must present the same after the re-registration, or the OLT activates again:
 * the recorded loop (B: 23 Activates, C: 13), every saved record refused at the re-registration as "not a valid pretence record"
 * (omcid_swdl_pretend_parse refused over = 0 until W868). Checks named "swdl loop" (cli_mutants.py group SL). */
static const u8 PLANNED[14] = { 'P','L','A','N','N','E','D','-','A','O','C','K','3','8' };   /* the OLT's planned version */
static const u8 STANDBY[14] = { 'S','T','A','N','D','B','Y','-','A','O','C','K','1','2' };   /* the other image's */

/* ME 7 instance inst as the MIB upload carries it: the 14 version bytes, committed, active, valid (attributes 1-4). The snapshot
 * is taken first, as the MIB build that precedes every recorded upload takes it (omcid_mib.c mib_reset_ex: the template's ME 7
 * lines are in the MIB then; a MIB upload with data sync 0 serves that snapshot, stock2 0x41fd98) — the harness's setup builds
 * the MIB without a template and creates ME 7 after it */
static bool up7(u16 inst, u8 out[17])
{
	const u8 *u;
	(void)mib_copy_latch(&g_mib);         /* ctx-less: the snapshot's own reads, no UNI refresh through the driver */
	u = uploaded7(inst);
	if (!u)
		return false;
	memcpy(out, u, 17);
	return true;
}

/*@ sudo's OLT (DATA, W868 §3: every ME 7 read it made in reports A, B and C and what it did next — loop_recorded below derives it
 * from the recordings): after reading ME 7 it activates the image presenting its planned version when that image is not the
 * active one; while it is active it activates nothing. Returns the instance it activates, -1 none. */
static int olt_wants(const u8 u[2][17], const u8 planned[14])
{
	for (int i = 0; i < 2; i++)
		if (!memcmp(u[i], planned, 14) && u[i][16] == 1 && u[i][15] != 1)
			return i;
	return -1;
}

/* the in-process re-registration's ME 7 part (omcid_reload.c: rr_apply's omcid_swimage_reboot_read, then the MIB built again from
 * the template: ME 7's init reads the snapshot) */
static void rereg_me7(void)
{
	(void)omcid_swimage_reboot_read();
	mib_init(&g_mib);
	cap_ctx(&g_ctx, &g_mib, &g_cap);
	(void)mib_me_create(&g_mib, 7, 0, NULL);
	(void)mib_me_create(&g_mib, 7, 1, NULL);
	g_cap.total = g_cap.n = 0;
}

static void ident_planned(struct omcid_ident *id)
{
	memset(id, 0, sizeof *id);
	id->on = true;
	id->tm = -1;
	id->sw_set[0] = id->sw_set[1] = true;
	memcpy(id->sw[0], PLANNED, 14);       /* omcid_version (both images) ... */
	memcpy(id->sw[1], STANDBY, 14);       /* ... and omcid_version2 (image 1) — sudo's two settings in B and C */
	omcid_ident_set(id);
}

/*@ W1296 review: the W868 start in a state the daemon can be in — no identity version (the module's own picture: the real slots),
 * the boot loader's versions the OLT's planned one on image 0 and the other on image 1, the unit booted from image 1; the
 * snapshot taken after (rereg_me7), as the daemon takes it at its start. (With an identity version image 0 is presented running
 * from the start — OMCID-FIX(identity active image), t_swdl_ident_active — and the OLT has nothing to activate.) */
static void own_setup(void)
{
	omcid_ident_set(NULL);
	g_env_planned = true;                 /* before the first snapshot: a start with other versions drops the pretence */
	setup(OMCID_SWDL_PRETEND, 40000);
	g_env_planned = false;
	rereg_me7();
}

static char g_act_line[300];             /* the first Activate's syslog line */
/* play `gens` OLT generations (an ME 7 read in the MIB upload, the OLT's decision, the re-registration after an Activate);
 * the number of Activates the OLT sent; *act0 = the first Activate's answer */
static u32 olt_generations(u32 gens, u8 *act0)
{
	u8 rsp[OMCI_FRAME_MAX], u[2][17];
	struct omci_msg r;
	u32 acts = 0;
	*act0 = 0xff;
	for (u32 g = 0; g < gens; g++) {
		int want;
		if (!up7(0, u[0]) || !up7(1, u[1]))
			return 0xffffffffu;
		want = olt_wants(u, PLANNED);
		if (want < 0)
			continue;
		if (sw_x(OMCI_ACT_SW_ACTIVATE, (u16)want, NULL, 0, rsp, &r) <= 0)
			return 0xffffffffu;
		if (!acts) {
			*act0 = r.content[0];
			strlcpy(g_act_line, T.last, sizeof g_act_line);
		}
		acts++;
		rereg_me7();                      /* the re-registration the Activate asked for, 10 s later */
	}
	return acts;
}

static void t_swdl_real_slot(void)
{
	static struct omcid_ident id;
	static char doc[OMCID_OLTREQ_DOC];
	u8 rsp[OMCI_FRAME_MAX], c[32], u0[17], u1[17], act0;
	struct omci_msg r;
	struct omcid_swdl_pretend p;
	strbuf sb;
	u32 acts;
	g_runs1 = true;
	T.have_file = false;
	own_setup();
	expect(up7(0, u0) && up7(1, u1) && !memcmp(u0, PLANNED, 14) && u0[14] == 0 && u0[15] == 0 && u0[16] == 1 &&
	       !memcmp(u1, STANDBY, 14) && u1[14] == 1 && u1[15] == 1 && u1[16] == 1,
	       "swdl loop: the start = sudo's uploads before every Activate (B, C): image 0 valid with the planned version, neither "
	       "running nor committed; image 1 running + committed");
	acts = olt_generations(23u, &act0);
	expect(act0 == 0, "swdl loop: the OLT's Activate of the real slot answers [0] (stock2's success arm, pretended)");
	expect(strstr(g_act_line, "OLT ACTIVATE image 0 (\"PLANNED-AOCK38\", a real slot): PRETENDED") != NULL,
	       "swdl loop: the Activate's line names the version the OLT was shown (here the boot loader's own: no identity "
	       "version — the case where the RAM's differs is t_swdl_ident_active's)");
	expect(acts == 1u, "swdl loop: ONE Activate in 23 OLT generations (B recorded 23, one after every upload) — after the "
	       "pretended reboot the OLT sees its planned image running and stops");
	expect(T.nrereg == 1 && T.rereg_ms == OMCID_SWDL_REREG_DELAY_MS, "swdl loop: one re-registration asked for, 10 s after the Activate");
	expect(up7(0, u0) && up7(1, u1) && !memcmp(u0, PLANNED, 14) && u0[14] == 1 && u0[15] == 1 && u0[16] == 1 &&
	       !memcmp(u1, STANDBY, 14) && u1[14] == 0 && u1[15] == 0 && u1[16] == 1,
	       "swdl loop: after the re-registration the MIB upload shows image 0 running + committed with the version it presented "
	       "before (a real slot: only the flags move), image 1 valid, neither running nor committed");
	set_be16(c, 0xf000);
	expect(sw_x(OMCI_ACT_GET, 0, c, 2, rsp, &r) > 0 && r.content[0] == 0 && !memcmp(r.content + 3, PLANNED, 14) &&
	       r.content[3 + 14] == 1 && r.content[3 + 15] == 1 && r.content[3 + 16] == 1,
	       "swdl loop: a Get of 7/0 reports the same (running, committed, valid, the planned version)");
	expect(T.have_file && omcid_swdl_pretend_parse(T.saved, T.savedlen, &p) == 0 && p.valid && p.over == 0 && p.active == 0 &&
	       p.committed == 0 && p.basis_active == 1 && p.basis_committed == 1 && p.basis_valid[0] == 1 && p.basis_valid[1] == 1,
	       "swdl loop: the saved record of a real-slot Activate reads back (over 0 = no image of its own: the slots alone, on "
	       "the real basis image 1 running + committed)");
	{
		u8 v[14], cm, ac, va;
		expect(omcid_swimage_real_values(1, v, &cm, &ac, &va) && ac == 1 && cm == 1,
		       "swdl loop: the REAL values stay beside the pretence (image 1 runs, committed)");
	}
	sb_init(&sb, doc, sizeof doc);
	omcid_oltreq_render(&sb, 42, 1042);
	expect(sb_ok(&sb) && strstr(doc, "\"pretend\":{\"active\":true,\"running\":0,\"committed\":0,\"images\":[]") != NULL,
	       "swdl loop: the document's pretence: active, image 0 running + committed, no OLT image");
	expect_guard_rebuilt("swdl loop");
	done();
	/* the power cycle: a fresh start reads the record */
	own_setup();
	expect(up7(0, u0) && up7(1, u1) && u0[14] == 1 && u0[15] == 1 && u0[16] == 1 && !memcmp(u0, PLANNED, 14) &&
	       u1[14] == 0 && u1[15] == 0 && u1[16] == 1, "swdl loop: after a power cycle the same (the record is read at the start)");
	expect(olt_generations(23u, &act0) == 0u, "swdl loop: after the power cycle the OLT activates nothing (C started without a "
	       "readable record and the OLT activated at once)");
	expect_guard_rebuilt("swdl loop power cycle");
	done();
	/*@ the same unit with an identity naming the planned version (sudo's B / C settings), set before the snapshot as the daemon
	 * sets it: image 0 is presented running + committed from the start and the OLT activates nothing (fails without
	 * OMCID-FIX(identity active image): the start would be the real slots and the OLT would activate image 0) */
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	ident_planned(&id);
	rereg_me7();
	expect(up7(0, u0) && up7(1, u1) && !memcmp(u0, PLANNED, 14) && u0[14] == 1 && u0[15] == 1 && u0[16] == 1 &&
	       u1[14] == 0 && u1[15] == 0 && u1[16] == 1 && olt_generations(23u, &act0) == 0u && T.nrereg == 0,
	       "swdl loop: with the identity's versions image 0 runs from the start: no Activate, no re-registration");
	done();
	omcid_ident_set(NULL);
	g_runs1 = false;
	T.have_file = false;
}
OMCID_UTEST(t_swdl_real_slot);

/*@ ================================================================================ W1294: the identity's image 0 RUNS
 * OMCID-FIX(identity active image) (Tersine's r682 report, 2026-11-14: Turknet over Turk Telekom, a Nokia OLT — the unit boots
 * image 1, omcid_version = the version his ONT ran (identity ALCL / G-010G-R), omcid_version2 = its other image's; the OLT activated image 0, the
 * pretence record says so: image 0 running + committed, no image of its own). t_swdl_real_slot above takes the snapshot BEFORE
 * the identity is set — the real flags, the picture a module with no version of its own presents; the daemon sets the identity
 * first (omcid_main.c: omcid_ident_set before omcid_swimage_boot_read, and rr_apply before omcid_swimage_reboot_read), which
 * rereg_me7 models here. Checks named "ident active". */
static void t_swdl_ident_active(void)
{
	static struct omcid_ident id;
	u8 rsp[OMCI_FRAME_MAX], u0[17], u1[17], act0, v[14], cm, ac, va;
	struct omci_msg r;
	struct omcid_swdl_pretend p;
	g_runs1 = true;
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	ident_planned(&id);
	rereg_me7();                          /* the daemon's start: the identity in force when the snapshot is taken */
	expect(up7(0, u0) && up7(1, u1) && !memcmp(u0, PLANNED, 14) && u0[14] == 1 && u0[15] == 1 && u0[16] == 1 &&
	       !memcmp(u1, STANDBY, 14) && u1[14] == 0 && u1[15] == 0 && u1[16] == 1,
	       "ident active: booted from image 1, the MIB upload shows the identity's version (image 0) running + committed, "
	       "the second version (image 1) valid, neither");
	expect(omcid_swimage_real_values(1, v, &cm, &ac, &va) && ac == 1 && cm == 1,
	       "ident active: the REAL values stay what the unit runs (image 1, committed) for the logs and the pretence basis");
	expect(olt_generations(23u, &act0) == 0u && T.nrereg == 0,
	       "ident active: sudo's / Tersine's OLT activates nothing in 23 generations (its planned version runs), no re-registration");
	/* a Commit of the other image with no Activate: the running image stays the one the OLT was shown */
	expect(sw_x(OMCI_ACT_SW_COMMIT, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0 && T.have_file &&
	       omcid_swdl_pretend_parse(T.saved, T.savedlen, &p) == 0 && p.valid && p.active == 0 && p.committed == 1,
	       "ident active: a Commit of image 1 alone records image 0 still running (the presented one, not the slot our "
	       "firmware boots), image 1 committed");
	done();
	/* the other flash slot invalid (or no second slot): image 1 still presents the identity's second version, so it is valid */
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	env_put("image1_is_valid", "0");
	env_put("committed_image", "0");
	g_runs1 = false;
	T.mtd = MTD_IMAGE0_RUNS;
	ident_planned(&id);
	rereg_me7();
	expect(up7(0, u0) && up7(1, u1) && u0[14] == 1 && u0[15] == 1 && u0[16] == 1 && !memcmp(u1, STANDBY, 14) &&
	       u1[14] == 0 && u1[15] == 0 && u1[16] == 1 && omcid_swimage_real_values(1, v, &cm, &ac, &va) && va == 0,
	       "ident active: the real image 1 invalid -> image 1 presented valid with the identity's second version (the real "
	       "value stays 0)");
	done();
	g_runs1 = true;
	/* no version of the identity (the module's own): the real flags, as stock2 */
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);
	ident_planned(&id);
	id.sw_set[0] = id.sw_set[1] = false;
	rereg_me7();
	expect(up7(0, u0) && up7(1, u1) && u0[14] == 0 && u0[15] == 0 && u1[14] == 1 && u1[15] == 1 &&
	       !memcmp(u1, "REAL-IMAGE1-V0", 14), "ident active: no identity version -> the real slots (image 1 running + "
	       "committed, the boot loader's version)");
	/* image 1's version alone typed: image 0 presents the module's own, so the real flags stay */
	id.sw_set[1] = true;
	rereg_me7();
	expect(up7(0, u0) && up7(1, u1) && u0[15] == 0 && u1[15] == 1 && !memcmp(u1, STANDBY, 14),
	       "ident active: only the second version typed -> the real flags (image 1 running)");
	done();
	/*@ the pretence is identity state (W1294 follow-up): the OLT activates image 1 (a real slot presenting the second version);
	 * then OUR sysupgrade moves the real slot (the unit boots image 0, the boot loader's versions change) under an unchanged
	 * identity — the pretence is kept, so the OLT sees what it activated and activates nothing; a change of the identity's
	 * version drops it */
	T.have_file = false;
	ident_planned(&id);                   /* set before the snapshot, as the daemon does */
	setup(OMCID_SWDL_PRETEND, 40000);
	expect(up7(1, u1) && u1[15] == 0 && sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0 &&
	       T.have_file, "ident active: the OLT activates image 1 (a real slot): pretended, saved");
	/*@ W1320: the one state where the RAM version and the presented one differ (the boot loader's REAL-IMAGE1-V0, the identity's
	 * second version) — since W1296 t_swdl_real_slot starts with no identity version, where the two are the same */
	expect(strstr(T.last, "OLT ACTIVATE image 1 (\"STANDBY-AOCK12\", a real slot): PRETENDED") != NULL &&
	       !strstr(T.last, "REAL-IMAGE1-V0"),
	       "ident active: the Activate's line names the version the OLT was shown (the identity's second), not the RAM's");
	rereg_me7();
	expect(up7(0, u0) && up7(1, u1) && u1[14] == 1 && u1[15] == 1 && u0[14] == 0 && u0[15] == 0,
	       "ident active: after the re-registration image 1 is presented running + committed (the pretence)");
	done();
	g_runs1 = false;                      /* our own upgrade: the other real slot, other boot loader versions */
	setup(OMCID_SWDL_PRETEND, 40000);
	env_put("image0_version", "OUR-NEW-FW-001");
	env_put("image1_version", "OUR-OLD-FW-000");
	rereg_me7();
	expect(T.have_file && T.ndel == 0 && up7(0, u0) && up7(1, u1) && u1[14] == 1 && u1[15] == 1 && !memcmp(u1, STANDBY, 14) &&
	       u0[14] == 0 && u0[15] == 0 && !memcmp(u0, PLANNED, 14),
	       "ident active: a change of OUR real slots (sysupgrade) under the same identity keeps the pretence: image 1 still "
	       "running + committed with the identity's versions");
	expect(up7(0, u0) && up7(1, u1), "ident active: ME 7 readable after the slot change");
	{
		u8 uu[2][17];
		memcpy(uu[0], u0, 17);
		memcpy(uu[1], u1, 17);
		expect(olt_wants(uu, STANDBY) < 0, "ident active: an OLT wanting the second version activates nothing after our upgrade");
	}
	memcpy(id.sw[1], "STANDBY-AOCK99", 14);   /* the owner changes the identity's second version */
	rereg_me7();
	expect(!T.have_file && T.ndel == 1 && up7(0, u0) && up7(1, u1) && u0[14] == 1 && u0[15] == 1 && u1[14] == 0 &&
	       u1[15] == 0, "ident active: a change of the identity's version drops the pretence (image 0 running again)");
	done();
	omcid_ident_set(NULL);
	g_runs1 = false;
	T.have_file = false;
}
OMCID_UTEST(t_swdl_ident_active);

/*@ ================================================================================ W1462 SW: the Activate keeps the commit
 * OMCID-FIX(swdl activate keeps commit) (the owner, 2026-12-07: "yep I agree we try to be indistinguishable"). Under a model
 * stating the behaviour activate_keeps_commit — the G-010G-R's three builds (CIG MecMgr: W868 §6, MEC_SetNextActiveImg @0x43cd44)
 * — an OLT's Activate moves the running image and keeps the commit; the OLT's Commit moves it; a restart of the UNIT (a new boot
 * id) runs the committed image again. Every other identity: the Activate also commits (stock2 0x4417a6), unchanged. The state
 * of every case is the tester's line of 2026-12-06 (port_scoping/tester_logs/2026-12-06_r696_sudo_swdl/, the excerpt's lines 5-8):
 * the identity's versions 3FE49717AOCK12 (image 0) and 3FE49717AOCK38 (image 1), image 0 presented running + committed. Checks
 * named "swdl keeps commit". */
static const u8 V12[14] = { '3','F','E','4','9','7','1','7','A','O','C','K','1','2' };
static const u8 V38[14] = { '3','F','E','4','9','7','1','7','A','O','C','K','3','8' };
static void kc_ident(struct omcid_ident *id)
{
	memset(id, 0, sizeof *id);
	id->on = true;
	id->tm = -1;
	id->sw_set[0] = id->sw_set[1] = true;
	memcpy(id->sw[0], V12, 14);
	memcpy(id->sw[1], V38, 14);
	omcid_ident_set(id);
}
/* an omcid start (a daemon start or a restart of the unit: the boot id says which): the pretence file kept, the model in force
 * set before the snapshot, as the daemon sets it */
static void kc_start(const struct omcid_persona *model, struct omcid_ident *id)
{
	omcid_test_persona_set(model);
	setup(OMCID_SWDL_PRETEND, 40000);
	kc_ident(id);
	rereg_me7();
}
/* the two instances as the MIB upload carries them: version, committed, active, valid */
static bool kc_is(const u8 *v0, u8 c0, u8 a0, const u8 *v1, u8 c1, u8 a1)
{
	u8 u0[17], u1[17];
	return up7(0, u0) && up7(1, u1) && !memcmp(u0, v0, 14) && u0[14] == c0 && u0[15] == a0 && u0[16] == 1 &&
	       !memcmp(u1, v1, 14) && u1[14] == c1 && u1[15] == a1 && u1[16] == 1;
}
static void kc_say(const char *when)
{
	u8 u0[17], u1[17];
	if (up7(0, u0) && up7(1, u1))
		SAY("swdl keeps commit | %s | ME 7 #0 %.14s committed %u active %u valid %u | #1 %.14s committed %u active %u valid %u\n",
		    when, (const char *)u0, u0[14], u0[15], u0[16], (const char *)u1, u1[14], u1[15], u1[16]);
}
static void t_swdl_keeps_commit(void)
{
	static struct omcid_ident id;
	const struct omcid_persona *g = omcid_persona_find("g010g_r");
	u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	struct omcid_swdl_pretend p;
	if (!g || !(g->policy.behaviours & OMCID_PQ_ACTIVATE_KEEPS_COMMIT)) {
		expect(0, "swdl keeps commit: the shipped G-010G-R model states the behaviour activate_keeps_commit");
		return;
	}
	g_boot_on = true;
	memset(g_bootid, 0x11, sizeof g_bootid);
	T.have_file = false;

	/* --- the tester's third row, replayed: the upload, the ISAM's Activate of image 1 (no download), its re-registration --- */
	kc_start(g, &id);
	expect(kc_is(V12, 1, 1, V38, 0, 0), "swdl keeps commit: the start = the excerpt's lines 5-8 (image 0 AOCK12 running + "
	       "committed, image 1 AOCK38 valid)");
	kc_say("row 3, before the Activate");
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0 && d7(1)[15] == 1 && d7(1)[14] == 0 &&
	       d7(0)[15] == 0 && d7(0)[14] == 1, "swdl keeps commit: Activate image 1 [0]; RAM: image 1 active, image 0 still committed");
	expect(T.nrereg == 1 && T.have_file && omcid_swdl_pretend_parse(T.saved, T.savedlen, &p) == 0 && p.active == 1 &&
	       p.committed == 0 && p.over == 0 && p.boot_set && !memcmp(p.boot, g_bootid, 16),
	       "swdl keeps commit: the record — image 1 running, image 0 committed, this boot's id; one re-registration asked for");
	expect(strstr(T.last, "1 running, 0 stays committed") != NULL,
	       "swdl keeps commit: the Activate's line says the commit stays");
	rereg_me7();
	expect(kc_is(V12, 1, 0, V38, 0, 1), "swdl keeps commit: after the re-registration (the excerpt's lines 15-18 recorded image 1 "
	       "committed): image 1 AOCK38 running NOT committed, image 0 AOCK12 committed — what the G-010G-R reports after its reboot");
	kc_say("row 3, after the Activate and the re-registration (the MIB reset's upload)");
	/* the Activate of the image already running: answered, the commit unchanged */
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0 &&
	       omcid_swdl_pretend_parse(T.saved, T.savedlen, &p) == 0 && p.active == 1 && p.committed == 0,
	       "swdl keeps commit: an Activate of the image already running [0], the commit unchanged");
	rereg_me7();
	expect(kc_is(V12, 1, 0, V38, 0, 1), "swdl keeps commit: ... and the re-registration presents the same");
	expect_guard_rebuilt("swdl keeps commit");
	done();

	/* --- a daemon restart in the same boot keeps the activation; a restart of the UNIT runs the committed image --- */
	kc_start(g, &id);
	expect(kc_is(V12, 1, 0, V38, 0, 1) && T.have_file, "swdl keeps commit: an omcid restart in the same boot: image 1 still runs");
	done();
	memset(g_bootid, 0x22, sizeof g_bootid);
	kc_start(g, &id);
	expect(kc_is(V12, 1, 1, V38, 0, 0), "swdl keeps commit: a restart of the unit without the OLT's Commit: image 0, the committed "
	       "one, runs again (as the G-010G-R boots it) — an OLT that wants image 1 activates it again");
	expect(!T.have_file && T.ndel == 1, "swdl keeps commit: ... and the record, now the picture's own, is removed");
	kc_say("a restart of the unit without a Commit");

	/* --- Activate, then the OLT's Commit: committed; it survives a restart of the unit --- */
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0, "swdl keeps commit: Activate image 1 again [0]");
	rereg_me7();
	expect(sw_x(OMCI_ACT_SW_COMMIT, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0 && d7(1)[14] == 1 && d7(0)[14] == 0 &&
	       omcid_swdl_pretend_parse(T.saved, T.savedlen, &p) == 0 && p.active == 1 && p.committed == 1 && !p.boot_set,
	       "swdl keeps commit: the OLT's Commit of image 1 [0]: committed; the record holds no boot id (the slots agree)");
	expect(kc_is(V12, 0, 0, V38, 1, 1), "swdl keeps commit: after the Commit image 1 running + committed");
	done();
	memset(g_bootid, 0x33, sizeof g_bootid);
	kc_start(g, &id);
	expect(kc_is(V12, 0, 0, V38, 1, 1), "swdl keeps commit: a restart of the unit after the Commit: image 1 still runs, committed");
	done();

	/* --- the record an earlier image wrote (no boot id): an Activate's (both slots one) reads as written; a Commit of the
	 * other image's (the slots differ) is a restart's: the committed image runs --- */
	memset(&p, 0, sizeof p);
	p.valid = true; p.active = 1; p.committed = 1;
	p.basis_valid[0] = p.basis_valid[1] = 1;
	memcpy(p.basis_ver[0], V12, 14);
	memcpy(p.basis_ver[1], V38, 14);
	{
		strbuf sb;
		sb_init(&sb, T.saved, sizeof T.saved);
		omcid_swdl_pretend_render(&p, &sb);
		T.savedlen = sb.len;
		T.have_file = true;
	}
	expect(strstr(T.saved, "boot=") == NULL, "swdl keeps commit: (the old record carries no boot id)");
	kc_start(g, &id);
	expect(kc_is(V12, 0, 0, V38, 1, 1) && T.have_file, "swdl keeps commit: an r696 / r698 record of an Activate (image 1 running + "
	       "committed) reads as written: the OLT is shown what it was shown before the upgrade");
	done();
	{
		char *q = strstr(T.saved, "active=1\n");
		if (q)
			q[7] = '0';                       /* the old Commit of the other image: running 0, committed 1 */
		T.saved[T.savedlen] = 0;
	}
	kc_start(g, &id);
	expect(kc_is(V12, 0, 0, V38, 1, 1), "swdl keeps commit: an old record running image 0 with image 1 committed: the restart that "
	       "upgraded the unit boots image 1, the committed one");
	done();

	/* --- every other identity: the stock rule, unchanged — the Activate commits --- */
	T.have_file = false;
	memset(g_bootid, 0x44, sizeof g_bootid);
	kc_start(NULL, &id);
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0 &&
	       omcid_swdl_pretend_parse(T.saved, T.savedlen, &p) == 0 && p.active == 1 && p.committed == 1 && !p.boot_set,
	       "swdl keeps commit: no such model (the module's own answers): the Activate also commits (stock2 0x4417a6)");
	rereg_me7();
	expect(kc_is(V12, 0, 0, V38, 1, 1), "swdl keeps commit: no such model: after the re-registration image 1 running + committed");
	done();
	memset(g_bootid, 0x55, sizeof g_bootid);
	kc_start(NULL, &id);
	expect(kc_is(V12, 0, 0, V38, 1, 1), "swdl keeps commit: no such model: a restart of the unit keeps it (it was committed)");
	done();
	/* ... a Commit of the image not running (stock2 writes committed_image; the unit boots it at its next start) */
	T.have_file = false;
	kc_start(NULL, &id);
	expect(sw_x(OMCI_ACT_SW_COMMIT, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0 &&
	       omcid_swdl_pretend_parse(T.saved, T.savedlen, &p) == 0 && p.active == 0 && p.committed == 1 && p.boot_set,
	       "swdl keeps commit: no such model: a Commit of image 1 while image 0 runs [0], recorded for this boot");
	done();
	kc_start(NULL, &id);
	expect(kc_is(V12, 0, 1, V38, 1, 0),
	       "swdl keeps commit: no such model: an omcid restart in the same boot: image 0 still runs, image 1 committed");
	done();
	memset(g_bootid, 0x66, sizeof g_bootid);
	kc_start(NULL, &id);
	expect(kc_is(V12, 0, 0, V38, 1, 1), "swdl keeps commit: no such model: the restart of the unit boots the committed image 1");
	done();

	/* --- REFUSE mode: Activate / Commit 3, nothing recorded, under the model too --- */
	T.have_file = false;
	omcid_test_persona_set(g);
	setup(OMCID_SWDL_REFUSE, 40000);
	kc_ident(&id);
	rereg_me7();
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 3 && !T.have_file && T.nrereg == 0,
	       "swdl keeps commit: refuse mode under the model: Activate [3], nothing recorded, no re-registration");
	done();

	omcid_test_persona_set(NULL);
	omcid_ident_set(NULL);
	g_boot_on = false;
	T.have_file = false;
}
OMCID_UTEST(t_swdl_keeps_commit);

#if !defined(__mips__)
/*@ ================================================================================ W868: the loop on the RECORDED sessions
 * OMCID_SWDL_LOOP_RECORDINGS=<trace>[:<trace>…] (make test-omcid-swdl-loop: sudo's scrubbed B and C traces,
 * port_scoping/tester_logs/2026-10-22_sudo_cig/, no identity value in them — tester_report.py). Each trace is read as the OLT
 * saw the session: every ME 7 read it made (a MIB upload's ME 7 rows, or Gets of both instances) is an OBSERVATION, and the
 * ME 7 action the OLT sent before its next read or MIB reset is what it did about it. From the recording:
 *   · the OLT's rule — the instance it activates (one, P) is never active in the observation before; an observation with P
 *     active is followed by no Activate (B's t=73 Gets, the pretence in force) — a contradiction is a FAIL;
 *   · our start = the recording's: the observation before the first Activate equals this harness's start (t_swdl_real_slot);
 *   · then OUR code plays as many OLT generations as the recording holds observations from that one on, the OLT deciding by the
 *     recorded rule: the recording looped (an Activate after every upload); ours must activate once.
 * Every check is named "swdl loop recorded"; one table row per trace on stderr. A trace with no Activate, or one whose rule
 * cannot be read, is BROKEN PROBE (a FAIL here; the make target counts the rows). */
enum { LV_READ = 1, LV_ACT, LV_COMMIT, LV_START, LV_RESET };
struct lobs { u8 f[2][3]; bool have[2]; int act; int act_inst; u32 t; };   /* f[inst] = committed, active, valid */
static struct lobs g_lobs[512];

static u32 loop_parse(const char *path, u32 *n_act, u32 *n_unattr, bool *ok)
{
	FILE *f = fopen(path, "r");
	char line[1024];
	u32 nobs = 0, last_seq = 0, seq, t;
	struct lobs cur;
	int kind = 0, rinst = -1;
	bool in_rec = false, have_last = false;
	*n_act = *n_unattr = 0;
	*ok = f != NULL;
	if (!f)
		return 0;
	memset(&cur, 0, sizeof cur);
	while (fgets(line, sizeof line, f)) {
		if (line[0] == '#' && sscanf(line, "#%u t=%us", &seq, &t) == 2) {
			const char *cls7 = strstr(line, "class 7 (Software image) inst 0x000");
			const char *up7 = strstr(line, "uploads ME 7 (Software image) inst 0x000");
			in_rec = false;
			if (have_last && seq <= last_seq)
				continue;                 /* a record already read (overlapping windows) */
			have_last = true;
			last_seq = seq;
			kind = 0;
			if (strstr(line, " down OLT>ONU ") && strstr(line, "MIB reset request")) {
				kind = LV_RESET;
			} else if (strstr(line, " up ONU>OLT ") && up7) {
				kind = LV_READ, rinst = up7[strlen("uploads ME 7 (Software image) inst 0x000")] - '0';
			} else if (strstr(line, " up ONU>OLT ") && cls7 && strstr(line, "Get response") && strstr(line, "result 0")) {
				kind = LV_READ, rinst = cls7[strlen("class 7 (Software image) inst 0x000")] - '0';
			} else if (strstr(line, " down OLT>ONU ") && cls7) {
				rinst = cls7[strlen("class 7 (Software image) inst 0x000")] - '0';
				kind = strstr(line, "Activate software request") ? LV_ACT : strstr(line, "Commit software request") ? LV_COMMIT :
				       strstr(line, "Start software download request") ? LV_START : 0;
			}
			if (kind == LV_RESET) {
				memset(&cur, 0, sizeof cur);
			} else if (kind == LV_READ && rinst >= 0 && rinst <= 1) {
				in_rec = true;            /* the attribute lines follow */
				cur.t = t;
			} else if (kind == LV_ACT || kind == LV_COMMIT || kind == LV_START) {
				if (kind == LV_ACT)
					(*n_act)++;
				if (nobs && !g_lobs[nobs - 1].act && rinst >= 0 && rinst <= 1)
					g_lobs[nobs - 1].act = kind, g_lobs[nobs - 1].act_inst = rinst;
				else
					(*n_unattr)++;
			}
			continue;
		}
		if (in_rec && kind == LV_READ) {
			u32 v;
			int k = strstr(line, "attr 2 Is committed = ") ? 0 : strstr(line, "attr 3 Is active = ") ? 1 :
				strstr(line, "attr 4 Is valid = ") ? 2 : -1;
			if (k >= 0 && sscanf(strrchr(line, '=') + 1, "%u", &v) == 1) {
				cur.f[rinst][k] = (u8)v;
				if (k == 2) {             /* the instance read whole */
					cur.have[rinst] = true;
					if (cur.have[0] && cur.have[1] && nobs < ARRAY_LEN(g_lobs)) {
						g_lobs[nobs] = cur;
						g_lobs[nobs].act = 0;
						g_lobs[nobs].act_inst = -1;
						nobs++;
						memset(&cur, 0, sizeof cur);
					}
				}
			} else if (line[0] != ' ') {
				in_rec = false;
			}
		}
	}
	fclose(f);
	return nobs;
}

static void t_swdl_loop_recorded(void)
{
	const char *list = getenv("OMCID_SWDL_LOOP_RECORDINGS");
	char paths[4096], *save = NULL, nm[400];
	if (!list || !*list)
		return;
	strlcpy(paths, list, sizeof paths);
	SAY("swdl loop recorded | trace | observations | recorded Activates (unattributed) | the OLT's instance | rule contradictions | "
	    "observations from the first Activate | ours: Activates in as many generations\n");
	for (char *p = strtok_r(paths, ":", &save); p; p = strtok_r(NULL, ":", &save)) {
		const char *base = strrchr(p, '/') ? strrchr(p, '/') + 1 : p;
		u32 nact, nun, nobs, first = 0xffffffffu, contra = 0, gens, ours;
		int P = -1;
		bool ok, rule = true;
		u8 act0, u0[17], u1[17];
		nobs = loop_parse(p, &nact, &nun, &ok);
		snprintf(nm, sizeof nm, "swdl loop recorded: %s opens and holds ME 7 reads and an Activate", base);
		expect(ok && nobs > 0 && nact > 0, nm);
		if (!ok || !nobs || !nact)
			continue;
		for (u32 i = 0; i < nobs; i++) {
			if (g_lobs[i].act != LV_ACT)
				continue;
			if (first == 0xffffffffu)
				first = i;
			if (P < 0)
				P = g_lobs[i].act_inst;
			else if (P != g_lobs[i].act_inst)
				rule = false;             /* two instances activated: not the one-image rule */
		}
		for (u32 i = 0; P >= 0 && i < nobs; i++) {
			const u8 *fp = g_lobs[i].f[P];
			if (g_lobs[i].act == LV_ACT && !(fp[2] == 1 && fp[1] == 0))
				contra++;                 /* activated while active, or invalid */
			if (fp[1] == 1 && g_lobs[i].act == LV_ACT)
				contra++;
		}
		snprintf(nm, sizeof nm, "swdl loop recorded: %s — the OLT's rule reads from the recording (one instance activated, "
			 "always after a read showing it valid and not active; never after one showing it active)", base);
		expect(rule && P >= 0 && first != 0xffffffffu && contra == 0, nm);
		if (!rule || P != 0 || first == 0xffffffffu)
			continue;                     /* the harness's start is image 0 = the planned slot */
		gens = nobs - first;
		g_runs1 = true;
		T.have_file = false;
		own_setup();                      /* the recording's start in a reachable state (the real slots) */ /*@ W1296 */
		snprintf(nm, sizeof nm, "swdl loop recorded: %s — the observation before the first Activate is the harness's start "
			 "(image 0 committed %u active %u valid %u, image 1 committed %u active %u valid %u)", base,
			 g_lobs[first].f[0][0], g_lobs[first].f[0][1], g_lobs[first].f[0][2], g_lobs[first].f[1][0],
			 g_lobs[first].f[1][1], g_lobs[first].f[1][2]);
		expect(up7(0, u0) && up7(1, u1) && u0[14] == g_lobs[first].f[0][0] && u0[15] == g_lobs[first].f[0][1] &&
		       u0[16] == g_lobs[first].f[0][2] && u1[14] == g_lobs[first].f[1][0] && u1[15] == g_lobs[first].f[1][1] &&
		       u1[16] == g_lobs[first].f[1][2], nm);
		ours = olt_generations(gens, &act0);
		SAY("swdl loop recorded | %s | %u | %u (%u) | %d | %u | %u | %u\n", base, nobs, nact, nun, P, contra, gens, ours);
		snprintf(nm, sizeof nm, "swdl loop recorded: %s — the recording looped (%u Activates over %u observations); ours, "
			 "playing %u generations with the recorded rule: ONE Activate, then the OLT sees its image running", base, nact,
			 nobs, gens);
		expect(nact > 1 && ours == 1u && act0 == 0, nm);
		expect_guard_rebuilt("swdl loop recorded");
		done();
		omcid_ident_set(NULL);
		g_runs1 = false;
		T.have_file = false;
	}
}
OMCID_UTEST(t_swdl_loop_recorded);
#endif

/*@ ================================================================================ whole pushes under the memory rule (W850)
 * OMCID_SWDL_IMAGES=<path>[:<path>…] (make test-omcid-swdl-real: the stashed OLT pushes and vendor images, gitignored): each image
 * is pushed through the DRIVER's window exactly as the OLT sends it, as itself and with its first four bytes changed (an unknown
 * format), under three memory conditions — the capture ADMITTED, REFUSED at the Start (MemAvailable 17,184 kB: the live unit's rest
 * level at r658, W831 §2) and DROPPED mid-way (MemAvailable under the floor at the middle window) — then the End, the re-sent End,
 * Activate, and a "power cycle" (a fresh start reading the saved pretence). Unset = nothing runs (the synthetic checks above are the
 * always-on proof; this group is the stash's). */
enum { RM_ADMIT, RM_REFUSE, RM_DROP, RM_N };
struct realres {
	u8 start, end1, end2, act;            /* the OLT-facing answers */
	u8 valid_end, ver_end[14];            /* ME 7 instance 1 after the End */
	u8 boot_ver[14], boot_act, boot_com, boot_valid;   /* ME 7 instance 1 after the power cycle */
	bool saved, kept, rereg;
	u8 capture;
	struct omcid_swdl_status st;
	u32 caplen;
	bool identical;                       /* the capture equals the pushed bytes */
	u32 reads;
};
static u8 real_window(u16 inst, const u8 *buf, u32 n, u32 w)
{
	u32 nsec = (n + 30u) / 31u, first = w * WIN, last = first + WIN < nsec ? first + WIN : nsec;
	u8 b[31];
	struct omci_rsp rsp;
	T.wlen = 0;
	for (u32 s = first; s < last; s++) {
		memset(b, 0, 31);
		memcpy(b, buf + s * 31u, s * 31u + 31u <= n ? 31u : n - s * 31u);
		memcpy(T.win + T.wlen, b, 31);
		T.wlen += 31;
	}
	if (section(inst, true, (u8)(last - 1u - first), b, 31, &rsp) != OMCI_MR_OK && rsp.clen == 0)
		return 0xff;
	return rsp.clen ? rsp.content[0] : 0xff;
}
static void real_run(const u8 *buf, u32 n, u8 *capbuf, int mode, struct realres *o)
{
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	u32 nw = ((n + 30u) / 31u + WIN - 1u) / WIN, crc = crc32_aal5(buf, n);
	memset(o, 0, sizeof *o);
	T.have_file = false;
	/*@ refused: under the admission level whatever the image (W1451 FWB lowered it to the floor + a margin: 17,184 kB, the live unit's
	 * rest at r658, admits a small image now) */
	setup(OMCID_SWDL_PRETEND, mode == RM_REFUSE ? (long)OMCID_SWDL_MEM_ADMIT_KB - 1L : (long)(n / 1024u + OMCID_SWDL_MEM_ADMIT_KB + 4096u));
	T.cap = capbuf;
	T.capmax = n;
	start_c(c, (u8)(WIN - 1u), n);
	o->start = sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r) > 0 ? r.content[0] : 0xff;
	for (u32 w = 0; w < nw; w++) {
		if (mode == RM_DROP && w == nw / 2u) {
			T.mem = (long)OMCID_SWDL_MEM_DROP_KB - 1;
			omcid_swimage_tick(1u);
			omcid_swimage_tick(1u + OMCID_SWDL_MEM_POLL_MS);
		}
		(void)real_window(1, buf, n, w);
	}
	end_c(c, crc, n);
	o->end1 = sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 ? r.content[0] : 0xff;
	o->valid_end = d7(1)[16];
	memcpy(o->ver_end, d7(1), 14);
	o->end2 = sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 ? r.content[0] : 0xff;
	o->act = sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 ? r.content[0] : 0xff;
	omcid_swimage_dl_status(&o->st);
	o->saved = T.have_file;
	o->kept = o->st.kept;
	o->capture = o->st.capture;
	o->rereg = T.nrereg > 0;
	o->caplen = T.have_bin ? T.caplen : 0u;
	o->identical = T.have_bin && T.caplen == n && memcmp(capbuf, buf, n) == 0;
	o->reads = T.nread;
	expect_guard("swdl real");
	done();
	/* the power cycle: a fresh start with the saved pretence */
	setup(OMCID_SWDL_PRETEND, 40000);
	memcpy(o->boot_ver, d7(1), 14);
	o->boot_com = d7(1)[14];
	o->boot_act = d7(1)[15];
	o->boot_valid = d7(1)[16];
	done();
	T.have_file = false;
}
/*@ ================================================================================ the matrix (always on; every check "swdl stream")
 * OMCID-FIX(swdl stream version): synthetic images past the stream's head, each pushed ADMITTED, REFUSED at the Start and DROPPED
 * mid-way. What the OLT sees — Start, End, the re-sent End, Activate — and what ME 7 reports after the End and after a power cycle
 * must be the admitted push's, for every image a version can be read from and for one that has none (unknown: stock2's refusal,
 * the same in all three). The one layout the window cannot read (a backward reference past its head) is read from the kept copy
 * when there is one — the declared bound, pinned below. */
static u8 g_mx[96 * 1024], g_mxcap[96 * 1024];
static void t_swdl_stream(void)
{
	struct fwt_opt o;
	u8 want[14];
	char nm[240];
	struct { const char *name; int kind; } IMG[] = {
		{ "a big-endian cramfs, sys.cfg 40 KiB in (a real zlib block)", 0 },
		{ "a little-endian cramfs, /etc across the head's end, sys.cfg 36 KiB in", 1 },
		{ "a MIPS uImage of 50,000 bytes (stock2's trailer)", 2 },
		{ "an unknown format (the cramfs with its first bytes changed)", 3 },
	};
	/* python3 zlib.compress(b"SWVER=3FE49717AOCK38\n", 6): 29 bytes inflating to 21 */
	static const u8 ZB[] = { 0x78,0x9c,0x0b,0x0e,0x0f,0x73,0x0d,0xb2,0x35,0x76,0x73,0x35,0xb1,0x34,0x37,0x34,0x77,0xf4,0x77,0xf6,
				 0x36,0xb6,0xe0,0x02,0x00,0x3e,0x29,0x05,0x32 };
	memset(want, 0, sizeof want);
	memcpy(want, FWT_SWVER, 14);
	for (u32 k = 0; k < ARRAY_LEN(IMG); k++) {
		struct realres res[RM_N];
		u32 n;
		const u8 *wv = IMG[k].kind == 2 ? (const u8 *)PUSHED_VER : want;
		bool ver = IMG[k].kind != 3, same = true;
		memset(&o, 0, sizeof o);
		o.big = IMG[k].kind != 1;
		o.gap = IMG[k].kind == 1 ? 20000u : 40000u;
		o.decoys = IMG[k].kind == 1 ? 1100u : 0u;
		o.zblk = ZB;
		o.zlen = sizeof ZB;
		o.zplain = 21u;
		if (IMG[k].kind == 2) {
			n = 50000u;
			for (u32 i = 0; i < n; i++)
				g_mx[i] = (u8)(i * 13u + 7u);
			memset(g_mx, 0, 64);
			g_mx[0] = 0x27; g_mx[1] = 0x05; g_mx[2] = 0x19; g_mx[3] = 0x56;
			g_mx[28] = 5; g_mx[29] = 5;
			memcpy(g_mx + n - 142u, PUSHED_VER, 14);
		} else {
			n = fwt_build(g_mx, sizeof g_mx, &o, NULL, NULL);
			if (IMG[k].kind == 3)
				g_mx[0] = 0x12, g_mx[1] = 0x34, g_mx[2] = 0x56, g_mx[3] = 0x78;
		}
		for (int m = 0; m < RM_N; m++)
			real_run(g_mx, n, g_mxcap, m, &res[m]);
		for (int m = 1; m < RM_N; m++) {
			const struct realres *a = &res[RM_ADMIT], *b = &res[m];
			if (a->start != b->start || a->end1 != b->end1 || a->end2 != b->end2 || a->act != b->act ||
			    a->valid_end != b->valid_end || memcmp(a->ver_end, b->ver_end, 14) || memcmp(a->boot_ver, b->boot_ver, 14) ||
			    a->boot_act != b->boot_act || a->boot_com != b->boot_com || a->boot_valid != b->boot_valid ||
			    a->saved != b->saved || a->rereg != b->rereg || a->st.fw.why != b->st.fw.why || a->st.fw.format != b->st.fw.format)
				same = false;
		}
		snprintf(nm, sizeof nm, "swdl stream: %s — refused and dropped mid-way get the admitted push's answers and ME 7 values", IMG[k].name);
		expect(n > 2u * OMCID_FWVER_HEAD && same, nm);
		snprintf(nm, sizeof nm, "swdl stream: %s — %s", IMG[k].name, ver ? "Start [0], End [6], re-sent End [0], Activate [0]; ME 7 "
			 "valid with its version after the End, running + committed with it after a power cycle; the pretence saved; one "
			 "re-registration" : "Start [0], End [6], re-sent End [0], Activate [0]; ME 7 valid with the version it had (W1451: the "
			 "CRC decides), running + committed with it after a power cycle");
		expect(ver ? res[RM_ADMIT].start == 0 && res[RM_ADMIT].end1 == 6 && res[RM_ADMIT].end2 == 0 && res[RM_ADMIT].act == 0 &&
			     res[RM_ADMIT].valid_end == 1 && !memcmp(res[RM_ADMIT].ver_end, wv, 14) && res[RM_ADMIT].boot_act == 1 &&
			     res[RM_ADMIT].boot_com == 1 && res[RM_ADMIT].boot_valid == 1 && !memcmp(res[RM_ADMIT].boot_ver, wv, 14) &&
			     res[RM_ADMIT].saved && res[RM_ADMIT].rereg
			   : res[RM_ADMIT].start == 0 && res[RM_ADMIT].end1 == 6 && res[RM_ADMIT].end2 == 0 && res[RM_ADMIT].act == 0 &&
			     res[RM_ADMIT].valid_end == 1 && res[RM_ADMIT].boot_act == 1 && res[RM_ADMIT].boot_com == 1 &&
			     res[RM_ADMIT].saved && res[RM_ADMIT].rereg && !memcmp(res[RM_ADMIT].boot_ver, "REAL-IMAGE1-V0", 14), nm);
		snprintf(nm, sizeof nm, "swdl stream: %s — admitted: kept, byte-identical; refused / dropped: not kept "
			 "(memory_admission / memory_pressure); the copy never read back", IMG[k].name);
		expect(res[RM_ADMIT].kept && res[RM_ADMIT].caplen == n && res[RM_ADMIT].identical && !res[RM_REFUSE].kept &&
		       res[RM_REFUSE].st.capture_reason == OMCID_SWDL_WHY_ADMISSION && !res[RM_DROP].kept &&
		       res[RM_DROP].st.capture == OMCID_SWDL_CAP_DROPPED && res[RM_DROP].st.capture_reason == OMCID_SWDL_WHY_PRESSURE &&
		       res[RM_ADMIT].reads + res[RM_REFUSE].reads + res[RM_DROP].reads == 0, nm);
	}
	/* the declared bound: sys.cfg's data BEFORE the directory naming it, past the head (mkcramfs never writes it) — the window
	 * cannot hold it (stream_passed); the kept copy can: stored when admitted, stock2's refusal when refused / dropped */
	{
		struct realres res[RM_N];
		u32 n;
		memset(&o, 0, sizeof o);
		o.gap = 20000u;
		o.cfg_first = true;
		o.zblk = ZB;
		o.zlen = sizeof ZB;
		o.zplain = 21u;
		n = fwt_build(g_mx, sizeof g_mx, &o, NULL, NULL);
		for (int m = 0; m < RM_N; m++)
			real_run(g_mx, n, g_mxcap, m, &res[m]);
		expect(res[RM_ADMIT].end1 == 6 && res[RM_ADMIT].end2 == 0 && res[RM_ADMIT].act == 0 && res[RM_ADMIT].reads > 0 &&
		       !memcmp(res[RM_ADMIT].boot_ver, want, 14),
		       "swdl stream: a backward layout past the head, admitted -> read from the KEPT copy (the window's bound): stored, pretended");
		expect(res[RM_REFUSE].end1 == 6 && res[RM_REFUSE].end2 == 0 && res[RM_REFUSE].act == 0 && res[RM_REFUSE].reads == 0 &&
		       res[RM_REFUSE].st.fw.why == OMCID_FWVER_WHY_PASSED && !res[RM_REFUSE].st.have_version && res[RM_DROP].end2 == 0 &&
		       res[RM_DROP].st.fw.why == OMCID_FWVER_WHY_PASSED && res[RM_DROP].reads == 0,
		       "swdl stream: a backward layout past the head, refused / dropped -> stored (W1451: the CRC decides), version unknown, "
		       "why stream_passed, no read of a copy that is not there");
	}
}
OMCID_UTEST(t_swdl_stream);

/*@ ================================================================================ W1451 FWB: what the OLT is answered for ANY
 * format and size (every check "swdl fwb"). GENERATED images only (never a private file): each container of the table
 * (omcid_fwfmt.h) with its version where the measured vendor images carry it, the shape scan (one candidate / several), an
 * unknown format (stored, version unknown, kept when it fits), the owner's key (gpon.onu.olt_fw_version) at once and at the next
 * End. The harness presents REAL-IMAGE0-V1 / REAL-IMAGE1-V0: the shape scan's prefix "REAL-IMAGE" holds (>= 4). */
static u32 fwb_fill(u8 *b, u32 n, u32 seed)
{
	for (u32 i = 0; i < n; i++) {                /* xorshift bytes: no text run of the presented shape by chance (checked below) */
		seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
		b[i] = (u8)(seed >> 8);
	}
	return seed;
}
static void fwb_put(u8 *b, u32 off, const char *s, u32 n) { memcpy(b + off, s, n); }
struct fwbcase { const char *name; u8 fmt, src; const char *want; };
static u32 fwb_image(int k, u8 *b, u32 n)
{
	(void)fwb_fill(b, n, 0x9e3779b9u + (u32)k);
	switch (k) {
	case 0:                                      /* HWNP: 2 items, product list 256 B, item size 360; item 0's version at 36+256+288 */
		memset(b, 0, 1012);
		fwb_put(b, 0, "HWNP", 4);
		b[20] = 2; b[26] = 0; b[27] = 1; b[28] = 0x68; b[29] = 1;      /* items 2, list 256 (LE16), item size 360 (LE32) */
		fwb_put(b, 36 + 256 + 16, "flash:rootfs", 12);
		fwb_put(b, 36 + 256 + 272, "ROOTFS", 6);
		fwb_put(b, 36 + 256 + 288, "V500R024C10SPC106B006", 21);
		break;
	case 1:                                      /* ZTE: 99999999 44444444; garbage at 36, the version at 76 (F670L / F6600P) */
		memset(b, 0x99, 4); memset(b + 4, 0x44, 4);
		b[75] = 0x01; fwb_put(b, 76, "V1.1.20P3N6B\0", 13);
		break;
	case 2:                                      /* "Copyright" header: the version at 124 */
		fwb_put(b, 0, "Copyright", 9);
		fwb_put(b, 124, "3FE45464AOCK21\0", 15);
		break;
	case 3:                                      /* Skyworth HDR2: at 48, ended by a newline */
		fwb_put(b, 0, "HDR2", 4);
		fwb_put(b, 48, "V1.1.0.7\n", 9);
		break;
	case 4:                                      /* MitraStar: the field at 174, the part after its last '_' */
		fwb_put(b, 0, "6\0\0\0MSTC", 8);
		fwb_put(b, 174, "BR_g3.5_100VNZ0b33\0", 19);
		break;
	case 5:                                      /* Sercomm: the text run that ends the image */
		b[0] = 0x21; b[1] = 0x00; b[2] = 0xff; b[3] = 0x03;
		b[n - 14] = 0x01; fwb_put(b, n - 13, "SCOMFGS202306", 13);
		break;
	case 6:                                      /* D-Link tar: "<model>_<version> -- <date>" in the last member */
		memset(b, 0, 16);
		fwb_put(b, 0, "fwu.sh", 6);
		b[n - 9000] = 0; fwb_put(b, n - 8999, "DPN-FX3060V_V2.0.6 -- Thu Nov 21", 32); b[n - 8967] = 0;
		break;
	case 7:                                      /* unknown format, ONE string of the presented shape: the shape scan */
		b[0] = 0x15; b[1] = 0x9f;
		b[30000] = 0; fwb_put(b, 30001, "REAL-IMAGE7-V2", 14); b[30015] = 0;
		break;
	case 8:                                      /* unknown, TWO different such strings: no version (never a guess) */
		b[0] = 0x15; b[1] = 0x9f;
		b[30000] = 0; fwb_put(b, 30001, "REAL-IMAGE7-V2", 14); b[30015] = 0;
		b[50000] = 0; fwb_put(b, 50001, "REAL-IMAGE8-V3", 14); b[50015] = 0;
		break;
	default:                                     /* unknown, nothing: stored, version unknown */
		b[0] = 0x15; b[1] = 0x9f;
		break;
	}
	return n;
}
#if !defined(__mips__)
static void out_doc(const char *tag);
#endif
static void t_swdl_fwb(void)
{
	static const struct fwbcase C[] = {
		{ "hwnp (derived)", OMCID_FWVER_FMT_HWNP, OMCID_FWVER_SRC_HWNP_DERIVED, "V5R024C10S106" },
		{ "zte header (offset 76)", OMCID_FWVER_FMT_ZTE, OMCID_FWVER_SRC_HEADER_FIELD, "V1.1.20P3N6B" },
		{ "copyright header", OMCID_FWVER_FMT_COPYRIGHT, OMCID_FWVER_SRC_HEADER_FIELD, "3FE45464AOCK21" },
		{ "skyworth hdr2", OMCID_FWVER_FMT_HDR2, OMCID_FWVER_SRC_HEADER_FIELD, "V1.1.0.7" },
		{ "mitrastar", OMCID_FWVER_FMT_MSTC, OMCID_FWVER_SRC_HEADER_FIELD, "100VNZ0b33" },
		{ "sercomm tail", OMCID_FWVER_FMT_SERCOMM, OMCID_FWVER_SRC_TAIL, "SCOMFGS202306" },
		{ "dlink tar", OMCID_FWVER_FMT_DLINK, OMCID_FWVER_SRC_TAIL, "V2.0.6" },
		{ "unknown + one string of the shape", OMCID_FWVER_FMT_UNKNOWN, OMCID_FWVER_SRC_SHAPE, "REAL-IMAGE7-V2" },
		{ "unknown + two different strings", OMCID_FWVER_FMT_UNKNOWN, OMCID_FWVER_SRC_NONE, NULL },
		{ "unknown, nothing", OMCID_FWVER_FMT_UNKNOWN, OMCID_FWVER_SRC_NONE, NULL },
	};
	char nm[300];
	struct realres o;
	for (u32 k = 0; k < ARRAY_LEN(C); k++) {
		u32 n = fwb_image((int)k, g_mx, 60000u);
		u8 w[14];
		real_run(g_mx, n, g_mxcap, RM_ADMIT, &o);
		memset(w, 0, sizeof w);
		if (C[k].want)
			memcpy(w, C[k].want, strlen(C[k].want));
		snprintf(nm, sizeof nm, "swdl fwb: %s — Start [0], End [6], re-sent [0], Activate [0] (stored: the CRC decides); ME 7 %s; "
			 "the copy kept; format %s, how %s", C[k].name, C[k].want ? C[k].want : "keeps the version it had",
			 omcid_fwver_format_name(C[k].fmt), C[k].src ? omcid_fwver_source_name(C[k].src) : "unknown");
		expect(o.start == 0 && o.end1 == 6 && o.end2 == 0 && o.act == 0 && o.valid_end == 1 && o.saved && o.rereg && o.kept &&
		       o.identical && o.st.fw.format == C[k].fmt && o.st.fw.source == C[k].src &&
		       o.st.have_version == (C[k].want != NULL) &&
		       !memcmp(o.ver_end, C[k].want ? w : (const u8 *)"REAL-IMAGE1-V0", 14) &&
		       o.st.fw.derived == (k == 0) && (k != 8 || o.st.fw.why == OMCID_FWVER_WHY_AMBIGUOUS), nm);
	}
	/* the owner's key: at once on the instance the last download stored (version unknown), then at the next End over a read one */
	{
		u8 rsp[OMCI_FRAME_MAX], c[32];
		struct omci_msg r;
		struct omcid_swdl_status st;
		u32 n = fwb_image(9, g_mx, 60000u), nw = ((n + 30u) / 31u + WIN - 1u) / WIN;
		T.have_file = false;
		setup(OMCID_SWDL_PRETEND, 40000);
		start_c(c, (u8)(WIN - 1u), n);
		(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
		for (u32 w = 0; w < nw; w++)
			(void)real_window(1, g_mx, n, w);
		end_c(c, crc32_aal5(g_mx, n), n);
		(void)sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r);
		(void)sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r);
		omcid_swimage_owner_version(&g_mib, (const u8 *)"OWNER-VER-0001", 14);
		omcid_swimage_dl_status(&st);
		expect(!memcmp(d7(1), "OWNER-VER-0001", 14) && d7(1)[16] == 1 && st.have_version && st.fw.source == OMCID_FWVER_SRC_OWNER &&
		       strstr(T.last, "owner's version"),
		       "swdl fwb: the owner's key on a stored image of unknown version -> ME 7 reports it at once (how owner)");
		expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0 && T.have_file, "swdl fwb: then Activate [0]");
		done();
		setup(OMCID_SWDL_PRETEND, 40000);
		expect(!memcmp(d7(1), "OWNER-VER-0001", 14) && d7(1)[15] == 1,
		       "swdl fwb: after the power cycle ME 7 reports the owner's version running (the pretence carries it)");
		omcid_swimage_owner_version(&g_mib, (const u8 *)"OWNER-VER-0002", 14);
		n = fwb_image(1, g_mx, 60000u);                  /* a ZTE image: read V1.1.20P3N6B, the owner's value wins */
		nw = ((n + 30u) / 31u + WIN - 1u) / WIN;
		{
			struct me *me0 = mib_me_find(&g_mib, 7, 0);
			me0->data[14] = me0->data[15] = 0;
		}
		start_c(c, (u8)(WIN - 1u), n);
		(void)sw_x(OMCI_ACT_SW_DL_START, 0, c, 5, rsp, &r);
		for (u32 w = 0; w < nw; w++)
			(void)real_window(0, g_mx, n, w);
		end_c(c, crc32_aal5(g_mx, n), n);
		expect(sw_x(OMCI_ACT_SW_DL_END, 0, c, 8, rsp, &r) > 0 && r.content[0] == 6 && !memcmp(d7(0), "OWNER-VER-0002", 14),
		       "swdl fwb: the owner's key set before a push wins over the version read from it");
		omcid_swimage_owner_version(&g_mib, NULL, 0);
		T.have_file = false;
		done();
	}
	/*@ W1451 FWC, the bound of OMCID-FIX(swdl stored whatever the format): MEO's 2-byte push (FWP.md §5) is NOT stored — End [6],
	 * re-sent [1], 7/1 invalid, Activate [3] — even with the owner's key set; 64 bytes (OMCID_SWDL_IMAGE_MIN) of an unknown format
	 * are stored */
	for (u32 k = 0; k < 2; k++) {
		u8 rsp[OMCI_FRAME_MAX], c[32];
		struct omci_msg r;
		struct omcid_swdl_status st;
		u32 n = k ? OMCID_SWDL_IMAGE_MIN : 2u;
		u8 e1, e2, act, v1;
		(void)fwb_image(9, g_mx, 60000u);            /* unknown, nothing: 0x15 0x9f then noise */
		if (!k)                                      /* MEO's own bytes: ff fe (its END line's CRC 04c1e248 and sha256 b3d510ef…) */
			g_mx[0] = 0xff, g_mx[1] = 0xfe;
		T.have_file = false;
		setup(OMCID_SWDL_PRETEND, 40000);
		omcid_swimage_owner_version(&g_mib, (const u8 *)"OWNER-VER-0003", 14);
		start_c(c, k ? (u8)(WIN - 1u) : 63u, n);     /* MEO: a 64-section window, one AR = 1 section */
		(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
		(void)real_window(1, g_mx, n, 0);
		end_c(c, crc32_aal5(g_mx, n), n);
		e1 = sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 ? r.content[0] : 0xff;
		v1 = d7(1)[16];
		omcid_swimage_dl_status(&st);
		e2 = sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 ? r.content[0] : 0xff;
		act = sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 ? r.content[0] : 0xff;
		if (!k)
			expect(e1 == 6 && e2 == 1 && act == 3 && v1 == 0 && st.outcome == OMCID_SWDL_OUT_REJECTED && !st.have_version &&
			       st.fw.why == OMCID_FWVER_WHY_TOO_SHORT && st.kept && T.nsave == 0 && T.nrereg == 0 && st.crc_ours == 0x04c1e248u &&
			       strstr(T.last, "2 bytes: too short to be a firmware image"),
			       "swdl fwc: a 2-byte push (MEO) -> End [6], re-sent [1], 7/1 invalid, Activate [3] — not stored even with the "
			       "owner's key set (too_short), the bytes kept, logged");
		else
			expect(e1 == 6 && e2 == 0 && act == 0 && v1 == 1 && st.outcome == OMCID_SWDL_OUT_OK && st.fw.why != OMCID_FWVER_WHY_TOO_SHORT,
			       "swdl fwc: 64 bytes (OMCID_SWDL_IMAGE_MIN) of an unknown format -> End [6], re-sent [0], stored, Activate [0]");
#if !defined(__mips__)
		if (!k)
			out_doc("fwc_meo_2_bytes");
#endif
		omcid_swimage_owner_version(&g_mib, NULL, 0);
		T.have_file = false;
		done();
	}
	/* a CRC mismatch still answers 1 (as before) */
	{
		u8 rsp[OMCI_FRAME_MAX], c[32];
		struct omci_msg r;
		u32 n = fwb_image(0, g_mx, 60000u), nw = ((n + 30u) / 31u + WIN - 1u) / WIN;
		T.have_file = false;
		setup(OMCID_SWDL_PRETEND, 40000);
		start_c(c, (u8)(WIN - 1u), n);
		(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
		for (u32 w = 0; w < nw; w++)
			(void)real_window(1, g_mx, n, w);
		end_c(c, crc32_aal5(g_mx, n) ^ 1u, n);
		expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 1 && d7(1)[16] == 0,
		       "swdl fwb: an HWNP push whose CRC does not match -> [1], invalid (as before)");
		done();
	}
}
OMCID_UTEST(t_swdl_fwb);

#if !defined(__mips__)
/*@ W1451 FWB proof: a 46 MB HWNP-shaped stream (GENERATED, never held whole: the bytes are made per window), pushed with the
 * memory rule refusing the copy — accepted at the Start, every byte CRC'd, the version DERIVED on the stream, stored. Run only by
 * `make test-omcid-swdl-real` (OMCID_SWDL_BIG=1): 48,618 windows */
static u8 fwb_big_byte(u32 off)
{
	static const char V[] = "V500R024C10SPC106B006";
	u32 x;
	if (off < 1012u) {
		if (off < 4u) return (u8)"HWNP"[off];
		if (off == 20u) return 2u;
		if (off == 27u) return 1u;
		if (off == 28u) return 0x68u;
		if (off == 29u) return 1u;
		if (off >= 36u + 256u + 288u && off < 36u + 256u + 288u + 21u) return (u8)V[off - (36u + 256u + 288u)];
		return 0;
	}
	x = off * 2654435761u;
	x ^= x >> 15;
	return (u8)(x >> 7);
}
static void t_swdl_fwb_big(void)
{
	const char *on = getenv("OMCID_SWDL_BIG");
	const u32 n = 45987528u;                     /*@ the size of laz's HG8145X6-10 file */
	u8 rsp[OMCI_FRAME_MAX], c[32], b[31];
	struct omci_msg r;
	struct omci_rsp rr;
	struct omcid_swdl_status st;
	u32 nsec = (n + 30u) / 31u, crc = 0xFFFFFFFFu, bad = 0;
	if (!on || !*on)
		return;
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);            /* 40 MB available: the copy is refused, the download is not */
	start_c(c, (u8)(WIN - 1u), n);
	expect(sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r) > 0 && r.content[0] == 0, "swdl fwb big: a 46 MB Start -> [0]");
	for (u32 first = 0; first < nsec; first += WIN) {
		u32 last = first + WIN < nsec ? first + WIN : nsec;
		T.wlen = 0;
		for (u32 s = first; s < last; s++) {
			u32 k = s * 31u + 31u <= n ? 31u : n - s * 31u;
			memset(b, 0, 31);
			for (u32 i = 0; i < k; i++)
				b[i] = fwb_big_byte(s * 31u + i);
			for (u32 i = 0; i < k; i++) {        /* the test's own I.363.5 CRC (bitwise, MSB-first), over the image bytes only */
				crc ^= (u32)b[i] << 24;
				for (int j = 0; j < 8; j++)
					crc = crc & 0x80000000u ? crc << 1 ^ 0x04C11DB7u : crc << 1;
			}
			memcpy(T.win + T.wlen, b, 31);
			T.wlen += 31;
		}
		if (section(1, true, (u8)(last - 1u - first), b, 31, &rr) != OMCI_MR_OK || !rr.clen || rr.content[0] != 0)
			bad++;
	}
	end_c(c, ~crc, n);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 6 && bad == 0 && d7(1)[16] == 1 &&
	       !memcmp(d7(1), "V5R024C10S106", 13), "swdl fwb big: 46 MB HWNP -> every window [0], End [6], ME 7 valid with V5R024C10S106");
	omcid_swimage_dl_status(&st);
	expect(st.received == n && st.crc_olt == st.crc_ours && !st.kept && st.capture == OMCID_SWDL_CAP_NOT_KEPT &&
	       st.fw.format == OMCID_FWVER_FMT_HWNP && st.fw.source == OMCID_FWVER_SRC_HWNP_DERIVED && st.fw.derived &&
	       !strncmp(st.fw.release, "V500R024C10SPC106B006", 21),
	       "swdl fwb big: every byte counted and CRC'd, no RAM copy, the release read and the version derived on the stream");
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 0 &&
	       sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 0, "swdl fwb big: re-sent End [0], Activate [0]");
	SAY("swdl fwb big | 46 MB HWNP | Start 0 | End 6 / 0 | Activate 0 | %.14s (%s, derived) | capture %s\n", (const char *)d7(1),
	    omcid_fwver_source_name(st.fw.source), st.kept ? "kept" : "not kept");
	T.have_file = false;
	done();
}
OMCID_UTEST(t_swdl_fwb_big);
#endif

#if !defined(__mips__)
static const char *const RM_NAME[RM_N] = { "admitted", "refused", "dropped" };
static void ver_txt(const u8 *v, char *out)
{
	for (u32 i = 0; i < 14; i++)
		out[i] = v[i] >= 0x20 && v[i] < 0x7f ? (char)v[i] : v[i] ? '?' : '.';
	out[14] = 0;
}
/* OMCID_SWDL_IMAGES=<path>[=<version>|=none][:…] — each stashed image pushed as itself and as an unknown format, under the three
 * memory conditions: every answer and every ME 7 value equal to the admitted push's; the admitted capture byte-identical; the
 * version, when given, the one ME 7 reports (=none: no version, stock2's refusal); the kept copy never needed. One table row per
 * push on stderr; the window's own numbers (runs, ranges, bytes held) per image. Every check is named "swdl real". */
static void t_swdl_real(void)
{
	const char *list = getenv("OMCID_SWDL_IMAGES");
	char paths[4096], *save = NULL, nm[400];
	u32 nimg = 0;
	if (!list || !*list)
		return;
	strlcpy(paths, list, sizeof paths);
	SAY("swdl real | image | variant | memory | Start | End | End again | Activate | 7/1 after End (valid, version) | "
	    "after power cycle (active, committed, valid, version) | capture | format / source / why | copy reads\n");
	for (char *p = strtok_r(paths, ":", &save); p; p = strtok_r(NULL, ":", &save)) {
		char *eq = strchr(p, '=');
		const char *expv = eq ? eq + 1 : NULL, *base;
		FILE *f;
		long sz;
		u8 *buf, *cap;
		if (eq)
			*eq = 0;
		base = strrchr(p, '/') ? strrchr(p, '/') + 1 : p;
		f = fopen(p, "rb");
		snprintf(nm, sizeof nm, "swdl real: %s opens", base);
		expect(f != NULL, nm);
		if (!f)
			continue;
		(void)fseek(f, 0, SEEK_END);
		sz = ftell(f);
		(void)fseek(f, 0, SEEK_SET);
		buf = malloc((size_t)sz);
		cap = malloc((size_t)sz);
		expect(buf && cap && sz > 0 && fread(buf, 1, (size_t)sz, f) == (size_t)sz, "swdl real: the image read");
		fclose(f);
		nimg++;
		{
			/* the window on this image: fed one driver window (32 sections) at a time */
			static struct omcid_fwver_stream fs;
			struct omcid_fwver fr;
			bool ok;
			omcid_fwver_stream_init(&fs, (u32)sz);
			for (u32 o = 0; o < (u32)sz; o += 992u)
				omcid_fwver_stream_feed(&fs, buf + o, (u32)sz - o < 992u ? (u32)sz - o : 992u);
			ok = omcid_fwver_stream_result(&fs, &fr);
			SAY("swdl real | %s | the window: %s, %u runs, %u ranges, %u bytes held beyond its %u-byte head, decided at byte %u "
			    "of %ld\n", base, ok ? "a version" : omcid_fwver_why_name(fr.why), fs.runs, fs.nr, fs.used, OMCID_FWVER_HEAD,
			    fs.pos, sz);
		}
		for (int unk = 0; unk < 2; unk++) {
			struct realres res[RM_N];
			bool same = true;
			if (unk)
				buf[0] = 0x12, buf[1] = 0x34, buf[2] = 0x56, buf[3] = 0x78;   /* neither a uImage nor a cramfs */
			for (int m = 0; m < RM_N; m++) {
				char v1[15], v2[15];
				struct realres *o = &res[m];
				real_run(buf, (u32)sz, cap, m, o);
				ver_txt(o->ver_end, v1);
				ver_txt(o->boot_ver, v2);
				SAY("swdl real | %s | %s | %s | %u | %u | %u | %u | %u %s | %u %u %u %s | %s%s | %s / %s / %s | %u\n", base,
				    unk ? "unknown" : "as pushed", RM_NAME[m], o->start, o->end1, o->end2, o->act, o->valid_end, v1, o->boot_act,
				    o->boot_com, o->boot_valid, v2, o->kept ? "kept" : "not kept", o->identical ? " (byte-identical)" : "",
				    omcid_fwver_format_name(o->st.fw.format) ? omcid_fwver_format_name(o->st.fw.format) : "-",
				    omcid_fwver_source_name(o->st.fw.source) ? omcid_fwver_source_name(o->st.fw.source) : "-",
				    omcid_fwver_why_name(o->st.fw.why) ? omcid_fwver_why_name(o->st.fw.why) : "-", o->reads);
				if (m && (o->start != res[0].start || o->end1 != res[0].end1 || o->end2 != res[0].end2 || o->act != res[0].act ||
					  o->valid_end != res[0].valid_end || memcmp(o->ver_end, res[0].ver_end, 14) ||
					  memcmp(o->boot_ver, res[0].boot_ver, 14) || o->boot_act != res[0].boot_act ||
					  o->boot_com != res[0].boot_com || o->boot_valid != res[0].boot_valid || o->saved != res[0].saved ||
					  o->rereg != res[0].rereg || o->st.fw.why != res[0].st.fw.why || o->st.fw.format != res[0].st.fw.format))
					same = false;
			}
			snprintf(nm, sizeof nm, "swdl real: %s %s — refused and dropped mid-way get the admitted push's answers and ME 7 values; "
				 "the admitted capture byte-identical, the refused / dropped one not kept; the copy never read back", base,
				 unk ? "(unknown format)" : "(as pushed)");
			expect(same && res[RM_ADMIT].identical && !res[RM_REFUSE].kept && !res[RM_DROP].kept &&
			       res[RM_ADMIT].reads + res[RM_REFUSE].reads + res[RM_DROP].reads == 0, nm);
			if (unk || (expv && str_eq(expv, "none"))) {
				snprintf(nm, sizeof nm, "swdl real: %s %s — no version: stored all the same (W1451: the CRC decides) — End [6], "
					 "re-sent [0], Activate [0], running + committed with the version it had after a power cycle", base,
					 unk ? "(unknown format)" : "(as pushed)");
				expect(res[0].end1 == 6 && res[0].end2 == 0 && res[0].act == 0 && res[0].saved && res[0].boot_act == 1 &&
				       !res[0].st.have_version && !memcmp(res[0].boot_ver, "REAL-IMAGE1-V0", 14), nm);
			} else if (expv) {
				u8 w[14];
				memset(w, 0, sizeof w);
				memcpy(w, expv, strlen(expv) < 14 ? strlen(expv) : 14);
				snprintf(nm, sizeof nm, "swdl real: %s — End [6], re-sent [0], Activate [0]; ME 7 reports \"%s\" after the End and, "
					 "running + committed, after a power cycle", base, expv);
				expect(res[0].end1 == 6 && res[0].end2 == 0 && res[0].act == 0 && res[0].saved && res[0].rereg &&
				       !memcmp(res[0].ver_end, w, 14) && !memcmp(res[0].boot_ver, w, 14) && res[0].boot_act == 1 &&
				       res[0].boot_com == 1 && res[0].boot_valid == 1, nm);
			}
		}
		free(buf);
		free(cap);
	}
	expect(nimg > 0, "swdl real: at least one image pushed");
}
OMCID_UTEST(t_swdl_real);
#endif

#if !defined(__mips__)
/*@ ================================================================================ W1451 FWC: the stream out (every check "swdl out")
 * omcid_swstream.c driven as omcid's loop drives it (the SYS side's sends: non-blocking, on a socketpair) and read by the FOLLOWER's
 * own code (src/common/omng_oltimg.c, what `omng olt_image follow` runs). GENERATED images only. The windows are 256 sections
 * (7,936 B), simone's. Cases: a small image followed whole; a CRC mismatch (not the image); a reader that stalls (the copy lost
 * with a marked truncation, the OLT's answers unchanged, the section path's worst time measured with and without the stalled
 * reader); with OMCID_SWDL_BIG=1 the 46 MB HWNP-shaped stream read whole by a follower. */
#include <sys/socket.h>
#include <fcntl.h>
#include <time.h>

#define OUT_WIN 256u
typedef u8 (*out_gen)(u32 off);
static const u8 *g_out_buf;
static u8 out_buf_byte(u32 off) { return g_out_buf[off]; }
static long out_send(void *u, int fd, const void *p, u32 n)
{
	ssize_t k = send(fd, p, n, MSG_DONTWAIT | MSG_NOSIGNAL);
	(void)u;
	if (k < 0)
		return errno == EAGAIN || errno == EWOULDBLOCK ? -EAGAIN : -errno;
	return (long)k;
}
struct out_sink { struct sha256 sha; u32 n; };
static int out_take(void *u, const u8 *p, u32 n)
{
	struct out_sink *s = u;
	sha256_update(&s->sha, p, n);
	s->n += n;
	return 0;
}
static u64 out_ns(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (u64)ts.tv_sec * 1000000000u + (u64)ts.tv_nsec;
}
struct out_res {
	u32 bad_windows, sections;
	u8  end1, end2, act;
	int verdict;                  /* the follower's (0 = no follower) */
	u32 got;                      /* image bytes the follower handed on */
	u8  sha_follow[32], sha_img[32];
	u64 worst_ns, total_ns;       /* the section path (the handler call), worst and summed over every window */
	struct omcid_swstream_status ss;
	struct omcid_swdl_status st;
	char summary[700];
};
/* pump: flush the reader and (follow) read what it sent into the follower */
static void out_pump(int slot, int peer, bool follow, struct omng_oltimg_follow *f)
{
	static u8 b[65536];
	for (int guard = 0; guard < 100000; guard++) {
		int r = 0;
		ssize_t k;
		if (omcid_swstream_fd(slot) >= 0 && omcid_swstream_want_write(slot))
			r = omcid_swstream_flush(slot, out_send, NULL);
		if (r != 0 && omcid_swstream_fd(slot) >= 0) {
			omcid_swstream_detach(slot);       /* (the SYS side closes it: the test keeps the pair to read the rest) */
		}
		if (!follow)
			return;
		k = recv(peer, b, sizeof b, MSG_DONTWAIT);
		if (k > 0)
			(void)omng_oltimg_follow_feed(f, b, (u32)k);
		if (k <= 0 && (r != 0 || !omcid_swstream_want_write(slot) || omcid_swstream_fd(slot) < 0))
			return;
	}
}
/* one download of n bytes (byte at off = gen(off)) with a reader attached at the Start: `stall` = it never reads (its socket buffer
 * made small); `crc_flip` = the End carries a wrong CRC */
/* OMCID_FWC_DOCS=<dir>: each run's olt_requests document written there (the record's example documents) */
static void out_doc(const char *tag)
{
	static char doc[OMCID_OLTREQ_DOC];
	const char *dir = getenv("OMCID_FWC_DOCS");
	char path[512];
	strbuf sb;
	FILE *f;
	if (!dir || !*dir)
		return;
	sb_init(&sb, doc, sizeof doc);
	omcid_oltreq_render(&sb, 42, 1042);
	snprintf(path, sizeof path, "%s/%s.json", dir, tag);
	if ((f = fopen(path, "wb"))) {
		fwrite(doc, 1, sb.len, f);
		fclose(f);
	}
}
static const char *g_out_tag;
static void out_run(out_gen gen, u32 n, bool stall, bool crc_flip, bool reader, struct out_res *o)
{
	u8 rsp[OMCI_FRAME_MAX], c[32], b[31];
	struct omci_msg r;
	struct omci_rsp rr;
	struct omng_oltimg_follow f;
	struct out_sink sk;
	struct sha256 si;
	int sv[2] = { -1, -1 }, slot = -1;
	u32 nsec = (n + 30u) / 31u, crc = 0xFFFFFFFFu;
	memset(o, 0, sizeof *o);
	memset(&sk, 0, sizeof sk);
	sha256_init(&sk.sha);
	sha256_init(&si);
	omng_oltimg_follow_init(&f, true, out_take, &sk);
	T.have_file = false;
	setup(OMCID_SWDL_PRETEND, 40000);            /* the RAM copy refused above ~29 MB: the stream is the only way out */
	if (reader) {
		expect(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "swdl out: (a socketpair)");
		if (stall) {
			int sz = 4096;
			(void)setsockopt(sv[0], SOL_SOCKET, SO_SNDBUF, &sz, sizeof sz);
			(void)setsockopt(sv[1], SOL_SOCKET, SO_RCVBUF, &sz, sizeof sz);
		}
		slot = omcid_swstream_attach(sv[0]);
	}
	start_c(c, (u8)(OUT_WIN - 1u), n);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	for (u32 first = 0; first < nsec; first += OUT_WIN) {
		u32 last = first + OUT_WIN < nsec ? first + OUT_WIN : nsec;
		u64 t0, dt;
		T.wlen = 0;
		for (u32 s = first; s < last; s++) {
			u32 k = s * 31u + 31u <= n ? 31u : n - s * 31u;
			memset(b, 0, 31);
			for (u32 i = 0; i < k; i++)
				b[i] = gen(s * 31u + i);
			sha256_update(&si, b, k);
			for (u32 i = 0; i < k; i++) {
				crc ^= (u32)b[i] << 24;
				for (int j = 0; j < 8; j++)
					crc = crc & 0x80000000u ? crc << 1 ^ 0x04C11DB7u : crc << 1;
			}
			memcpy(T.win + T.wlen, b, 31);
			T.wlen += 31;
		}
		t0 = out_ns();
		if (section(1, true, (u8)(last - 1u - first), b, 31, &rr) != OMCI_MR_OK || !rr.clen || rr.content[0] != 0)
			o->bad_windows++;
		dt = out_ns() - t0;
		o->total_ns += dt;
		if (dt > o->worst_ns)
			o->worst_ns = dt;
		o->sections++;
		if (reader)
			out_pump(slot, sv[1], !stall, &f);   /* omcid's loop: the reader's POLLOUT (a stalled reader reads nothing) */
	}
	end_c(c, crc_flip ? ~crc ^ 1u : ~crc, n);
	o->end1 = sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 ? r.content[0] : 0xff;
	o->end2 = sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 ? r.content[0] : 0xff;
	o->act = sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 ? r.content[0] : 0xff;
	omcid_swstream_status(&o->ss);
	if (reader) {
		/* the stalled reader wakes up now: it reads what is left — the bytes it had, then its 'T' */
		for (int i = 0; i < 20000 && !f.verdict; i++)
			out_pump(slot, sv[1], true, &f);
		omcid_swstream_status(&o->ss);
		o->verdict = f.verdict;
		o->got = sk.n;
		sha256_final(&sk.sha, o->sha_follow);
		omng_oltimg_follow_summary(&f, o->summary, sizeof o->summary);
		if (omcid_swstream_fd(slot) >= 0)
			omcid_swstream_detach(slot);
		close(sv[0]);
		close(sv[1]);
	}
	sha256_final(&si, o->sha_img);
	omcid_swimage_dl_status(&o->st);
	if (g_out_tag)
		out_doc(g_out_tag);
	g_out_tag = NULL;
	expect_guard("swdl out");
	T.have_file = false;
	done();
}
static u8 out_small_byte(u32 off) { u32 x = off * 2246822519u; x ^= x >> 13; return (u8)(x >> 5); }
static void t_swdl_out(void)
{
	static u8 img[200000];
	struct out_res o, o0;
	for (u32 i = 0; i < sizeof img; i++)
		img[i] = out_small_byte(i);
	img[0] = 0x15; img[1] = 0x9f;                /* an unknown format */
	g_out_buf = img;
	/* a reader attached at the Start gets the image whole, CRC-checked by itself */
	out_run(out_buf_byte, sizeof img, false, false, true, &o);
	expect(o.bad_windows == 0 && o.end1 == 6 && o.end2 == 0 && o.act == 0 && o.verdict == OMNG_OLTIMG_F_COMPLETE &&
	       o.got == sizeof img && !memcmp(o.sha_follow, o.sha_img, 32) && o.ss.state == OMCID_SWSTREAM_COMPLETE &&
	       o.ss.bytes == sizeof img && strstr(o.summary, "complete"),
	       "swdl out: a 200 kB push of an unknown format, a reader attached -> the follower gets it whole, its own CRC = the OLT's, "
	       "rc 0; the OLT's answers as without a reader (6 / 0 / 0); the document says complete");
	SAY("swdl out | small | %s\n", o.summary);
	/* a CRC mismatch: every byte came, but it is not the image */
	out_run(out_buf_byte, sizeof img, false, true, true, &o);
	expect(o.end1 == 1 && o.verdict == OMNG_OLTIMG_F_INCOMPLETE && strstr(o.summary, "NOT the image") && strstr(o.summary, "crc_mismatch"),
	       "swdl out: a CRC mismatch -> End [1] as before; the follower says NOT the image (crc_mismatch), rc 1");
	/* a reader that stalls: the copy is lost with a marked truncation; the download and its answers are not touched */
	{
		static u8 big[6042032];                  /* simone's size */
		for (u32 i = 0; i < sizeof big; i++)
			big[i] = out_small_byte(i * 7u);
		big[0] = 0x15; big[1] = 0x9f;
		g_out_buf = big;
		out_run(out_buf_byte, sizeof big, false, false, false, &o0);    /* no reader: the reference timing */
		g_out_tag = "fwc_6mb_stalled_reader";
		out_run(out_buf_byte, sizeof big, true, false, true, &o);
		expect(o.bad_windows == 0 && o.end1 == 6 && o.end2 == 0 && o.act == 0 && o0.end1 == 6 && o0.end2 == 0 && o0.act == 0 &&
		       o.verdict == OMNG_OLTIMG_F_TRUNCATED && o.got < sizeof big && o.ss.state == OMCID_SWSTREAM_TRUNCATED &&
		       strstr(o.ss.why, "fell behind") && strstr(o.summary, "TRUNCATED") && o.st.received == sizeof big,
		       "swdl out: a reader that stalls on a 6 MB push -> its copy is TRUNCATED and says so (the follower: rc 1), the "
		       "OLT's answers unchanged (every window 0, End 6 / 0, Activate 0), every byte still counted");
		SAY("swdl out | stalled reader | %s | the document: %s at %u\n", o.summary, o.ss.why, o.ss.why_at);
		SAY("swdl out | section path, 6 MB in %u windows of %u B | no reader: worst %.1f us, mean %.2f us | a stalled reader: "
		    "worst %.1f us, mean %.2f us\n", o.sections, OUT_WIN * 31u, o0.worst_ns / 1000.0, o0.total_ns / 1000.0 / o0.sections,
		    o.worst_ns / 1000.0, o.total_ns / 1000.0 / o.sections);
		/* the same with a reader that keeps up */
		out_run(out_buf_byte, sizeof big, false, false, true, &o);
		expect(o.verdict == OMNG_OLTIMG_F_COMPLETE && o.got == sizeof big && !memcmp(o.sha_follow, o.sha_img, 32),
		       "swdl out: a 6 MB push followed by a reader that keeps up -> whole");
		SAY("swdl out | section path, a reader that keeps up: worst %.1f us, mean %.2f us\n", o.worst_ns / 1000.0,
		    o.total_ns / 1000.0 / o.sections);
	}
	/* the 46 MB HWNP-shaped stream (OMCID_SWDL_BIG=1: make test-omcid-swdl-real) read whole by a follower */
	{
		const char *on = getenv("OMCID_SWDL_BIG");
		if (on && *on) {
			g_out_tag = "fwc_46mb_followed";
			out_run(fwb_big_byte, 45987528u, false, false, true, &o);
			expect(o.bad_windows == 0 && o.end1 == 6 && o.end2 == 0 && o.act == 0 && o.verdict == OMNG_OLTIMG_F_COMPLETE &&
			       o.got == 45987528u && !memcmp(o.sha_follow, o.sha_img, 32) && !o.st.kept && o.st.fw.source == OMCID_FWVER_SRC_HWNP_DERIVED,
			       "swdl out big: the 46 MB HWNP stream, no RAM copy (40 MB available) -> a follower reads it whole (its SHA-256 "
			       "= the pushed bytes', its CRC = the OLT's), ME 7 V5R024C10S106");
			SAY("swdl out big | %s | section path worst %.1f us, mean %.2f us over %u windows\n", o.summary, o.worst_ns / 1000.0,
			    o.total_ns / 1000.0 / o.sections, o.sections);
		}
	}
}
OMCID_UTEST(t_swdl_out);
#endif

#if !defined(__mips__)
/* a reader cut INSIDE a frame: the frame's rest comes as zeros and the 'T' after it, so the follower still decodes the truncation */
static u8 g_cut_out[2u << 20];
static u32 g_cut_n, g_cut_room;
static long cut_send(void *u, int fd, const void *p, u32 n)
{
	(void)u; (void)fd;
	if (!g_cut_room)
		return -EAGAIN;
	if (n > g_cut_room)
		n = g_cut_room;
	memcpy(g_cut_out + g_cut_n, p, n);
	g_cut_n += n;
	g_cut_room -= n;
	return (long)n;
}
static void t_swdl_out_cut(void)
{
	static u8 w[7936];
	struct omng_oltimg_follow f;
	struct omcid_swstream_status ss;
	int slot, r = 0;
	omcid_swstream_reset();
	slot = omcid_swstream_attach(99);
	omcid_swstream_dl_start(1, false, 4000000u);
	for (u32 i = 0; i < sizeof w; i++)
		w[i] = (u8)i;
	omcid_swstream_dl_data(w, sizeof w);
	g_cut_n = 0;
	g_cut_room = 2000u;                          /* the hello, the start, and part of the first data frame */
	(void)omcid_swstream_flush(slot, cut_send, NULL);
	{
		u64 worst = 0, sum = 0, at_cut = 0;
		for (u32 k = 0; k < 200; k++) {              /* ~1.6 MB more: past the ring (the cut happens on the way) */
			struct omcid_swstream_status b;
			u64 t0 = out_ns(), dt;
			omcid_swstream_status(&b);
			t0 = out_ns();
			omcid_swstream_dl_data(w, sizeof w);
			dt = out_ns() - t0;
			sum += dt;
			if (dt > worst)
				worst = dt;
			if (b.state == OMCID_SWSTREAM_STREAMING) {
				omcid_swstream_status(&b);
				if (b.state == OMCID_SWSTREAM_TRUNCATED)
					at_cut = dt;
			}
		}
		SAY("swdl out | the section path's added work (omcid_swstream_dl_data, one 7,936-byte window into the 1 MiB ring, host "
		    "ASan build): mean %.2f us, worst %.2f us, the call that cut the reader %.2f us\n", sum / 1000.0 / 200, worst / 1000.0,
		    at_cut / 1000.0);
	}
	omcid_swstream_status(&ss);
	g_cut_room = sizeof g_cut_out - g_cut_n;
	for (int i = 0; i < 100 && r == 0; i++)
		r = omcid_swstream_flush(slot, cut_send, NULL);
	omng_oltimg_follow_init(&f, true, NULL, NULL);
	expect(r == 1 && ss.state == OMCID_SWSTREAM_TRUNCATED && omng_oltimg_follow_feed(&f, g_cut_out, g_cut_n) == OMNG_OLTIMG_F_TRUNCATED &&
	       f.bytes == sizeof w,
	       "swdl out: a reader cut inside a frame -> that frame completed with zeros, then its 'T': the follower decodes TRUNCATED");
	omcid_swstream_detach(slot);
	omcid_swstream_reset();
}
OMCID_UTEST(t_swdl_out_cut);
#endif
