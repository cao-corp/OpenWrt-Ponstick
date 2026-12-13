/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_swimage.c — the unit tests of the "swimage" group (ME 7 Software image + the software-download actions;
 * omcid_me_swimage.c, omcid_swimage.h) in its REFUSE mode (gpon.onu.olt_fw_download = refuse, TASKS #622): #375's read-only
 * ME 7, byte for byte — every test below runs with that mode set (sw_setup), so this file IS the proof that `refuse` keeps
 * today's answers. The default PRETEND mode (D36) is test/omcid_test_swdl.c. Registered with OMCID_UTEST; each test builds
 * its own ctx + MIB.
 *
 * What is pinned:
 *   · every action's response bytes, baseline and extended, against stock2's handlers (VAs in omcid_me_swimage.c);
 *   · the boot-time attribute values from the env READ hook + /proc/mtd, the env read ORDER (= SPEC_swdownload §1's startup
 *     stream), and that a MIB-Reset re-serves the BOOT values without reading anything again;
 *   · ⛔ the read-only property: every WRITE seam the daemon has — the env write hook, the reboot and deferred-test hooks,
 *     the /dev/onu0 and /dev/optic0 ioctl seams, the EEPROM ioctl, the UNI lock — is a recorder, and a whole download
 *     (Start, sections, End, re-sent End, Activate, Commit, timeouts, error paths) must leave every one of them at zero.
 *     (The write / exec / file primitives themselves cannot appear in omcid_me_swimage.c: #pragma GCC poison.)
 */
#include "omcid_test.h"
#include "omcid_swimage.h"
#include "omcid_equip.h"
#include "crc32/crc32.h"
#include <string.h>
#include <unistd.h>

/* ================================================================================ the seams: fixtures + recorders */
static struct {
	/* READ fixtures */
	const char *env_name[8];
	const char *env_value[8];
	u32 nenv;
	char reads[16][24];          /* env names read, in order */
	u32 nread;
	const char *mtd;             /* /proc/mtd text; NULL = unreadable */
	u32 nmtd;
	u64 clock;
	bool no_clock;
	/* WRITE recorders — must stay 0 */
	u32 nreboot, ndefer, nsfp, nuni;
} S;

static int s_env_get(void *user, const char *name, char *buf, u32 cap)
{
	(void)user;
	if (S.nread < ARRAY_LEN(S.reads))
		strlcpy(S.reads[S.nread], name, sizeof S.reads[0]);
	S.nread++;
	for (u32 i = 0; i < S.nenv; i++)
		if (strcmp(S.env_name[i], name) == 0) {
			strlcpy(buf, S.env_value[i], cap);
			return 0;
		}
	return OMCID_ENV_ABSENT;
}
static u64 s_clock(void *user) { (void)user; return S.clock; }
static int s_reboot(void *user, u32 delay) { (void)user; (void)delay; S.nreboot++; return 0; }
static int s_defer(void *user, u32 d, u16 c, u16 i, u16 t, u8 dev)
{ (void)user; (void)d; (void)c; (void)i; (void)t; (void)dev; S.ndefer++; return 0; }
static int s_sfp(void *user, u32 dev, u32 cmd, void *p, u32 size)
{ (void)user; (void)dev; (void)cmd; (void)p; (void)size; S.nsfp++; return -1; }
static int s_uni(struct omci_ctx *ctx, u16 id) { (void)ctx; (void)id; S.nuni++; return 0; }
static long s_mtd(void *user, char *buf, u32 cap)
{
	(void)user;
	S.nmtd++;
	if (!S.mtd)
		return -1;
	return (long)strlcpy(buf, S.mtd, cap);
}

static void env_put(const char *name, const char *value)
{
	for (u32 i = 0; i < S.nenv; i++)
		if (strcmp(S.env_name[i], name) == 0) {
			S.env_value[i] = value;
			return;
		}
	S.env_name[S.nenv] = name;
	S.env_value[S.nenv++] = value;
}

#define MTD_HDR "dev:    size   erasesize  name\n" \
	"mtd0: 00040000 00010000 \"uboot\"\nmtd1: 00080000 00010000 \"uboot_env\"\n"
/* U-Boot's addmtdparts0 (booting image0): the other slot is named "image1" */
static const char MTD_IMAGE0_RUNS[] = MTD_HDR "mtd2: 00740000 00010000 \"linux\"\nmtd3: 00500000 00010000 \"rootfs\"\n"
	"mtd4: 00100000 00010000 \"rootfs_data\"\nmtd5: 00800000 00010000 \"image1\"\n";
/* addmtdparts1 (booting image1): "image0" names the other slot */
static const char MTD_IMAGE1_RUNS[] = MTD_HDR "mtd2: 00740000 00010000 \"image0\"\nmtd3: 00800000 00010000 \"linux\"\n"
	"mtd4: 00500000 00010000 \"rootfs\"\nmtd5: 00100000 00010000 \"rootfs_data\"\n";
static const char MTD_SINGLE[] = MTD_HDR "mtd2: 00f00000 00010000 \"firmware\"\n";

static struct mib g_mib;
static struct omci_ctx g_ctx;
static struct cap g_cap;

/* the configuration a typical unit has: both slots valid, image 0 committed and running */
static void env_default(void)
{
	env_put("image0_is_valid", "1");
	env_put("image1_is_valid", "1");
	env_put("committed_image", "0");
	env_put("image0_version", "V5-ABCDEFGHIJKL-TAIL");   /* 20 chars: the first 14 are served */
	env_put("image1_version", "SHORT");                  /* 5 chars: zero-padded to 14 */
}

/* hooks set, snapshot dropped, MIB built, the template's `7 0` / `7 1` created; the read counters are left as the boot
 * read made them, the WRITE recorders and the ioctl capture are zeroed AFTER the MIB build (other groups' inits run then) */
static void sw_setup(const char *mtd, bool clock)
{
	struct omcid_equip_hooks h;
	struct omcid_swimage_hooks sh;
	memset(&S, 0, sizeof S);
	env_default();
	S.mtd = mtd;
	S.no_clock = !clock;
	omcid_swimage_config_reset();
	omcid_swimage_mode_set(OMCID_SWDL_REFUSE);        /* this file pins the REFUSE mode */ /*@ TASKS #622 */
	omcid_equip_config_reset();
	memset(&h, 0, sizeof h);
	h.env_get = s_env_get; h.reboot = s_reboot; h.test_defer = s_defer;
	h.sfp_ioctl = s_sfp; h.uni_lock = s_uni;
	if (clock)
		h.clock_us = s_clock;
	omcid_equip_hooks_set(&h);
	memset(&sh, 0, sizeof sh);
	sh.proc_mtd = s_mtd;
	omcid_swimage_hooks_set(&sh);
	mib_init(&g_mib);
	cap_ctx(&g_ctx, &g_mib, &g_cap);
	S.nreboot = S.ndefer = S.nsfp = S.nuni = 0;
	S.nread = 0;
	(void)mib_me_create(&g_mib, 7, 0, NULL);
	(void)mib_me_create(&g_mib, 7, 1, NULL);
}
static void sw_done(void)
{
	omcid_swimage_config_reset();
	omcid_equip_config_reset();
}

/* the read-only property, asserted after every scenario */
static void expect_no_writes(const char *what)
{
	char n[96];
	/*@ (no env write: omcid has no env-write hook since TASKS #632 (b), OMCID-FIX(o7 latch not in the env) — by construction) */
	strlcpy(n, what, sizeof n);
	strlcat(n, ": no ioctl on /dev/onu0 or /dev/optic0", sizeof n);
	expect(g_cap.total == 0, n);
	strlcpy(n, what, sizeof n);
	strlcat(n, ": no reboot / deferred action / EEPROM ioctl / UNI lock", sizeof n);
	expect(S.nreboot == 0 && S.ndefer == 0 && S.nsfp == 0 && S.nuni == 0, n);
}

/* ---- frames ---- */
static int req_frame(u8 *buf, u16 tci, u8 mt, u16 inst, const u8 *content, u32 clen)
{
	return omci_frame_baseline(buf, tci, mt, 7, inst, content, clen);
}
static u32 mk_ext7(u8 *buf, u16 tci, u8 mt, u16 inst, const u8 *content, u16 clen)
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
/* a baseline request through msg_handle; *r = the parsed response; returns the response length or -1 */
static int sw_x(u8 action, u16 inst, const u8 *content, u32 clen, u8 *rsp, struct omci_msg *r)
{
	return xfer(&g_ctx, &g_mib, 0x0700, action, 7, inst, content, clen, rsp, r) == 0 ? (int)OMCI_BASELINE_LEN : -1;
}
static int sw_x_ext(u8 action, u16 inst, const u8 *content, u16 clen, u8 *rsp, struct omci_msg *r)
{
	u8 q[OMCI_FRAME_MAX];
	u32 n = mk_ext7(q, 0x0701, (u8)(action | OMCI_MT_AR), inst, content, clen);
	int len = msg_handle(&g_ctx, &g_mib, q, n, rsp, OMCI_FRAME_MAX);
	if (len <= 0 || omci_parse(rsp, (u32)len, r) != 0)
		return -1;
	return len;
}
/* the section handler called directly (the AR = 0 "no reply" contract — the dispatcher change is reported, not made) */
static enum omci_result sw_section_direct(u16 inst, bool ar, u8 secno, const u8 *data, u32 n, struct omci_rsp *rsp)
{
	u8 q[OMCI_BASELINE_LEN], c[32];
	struct omci_msg m;
	struct me *me = mib_me_find(&g_mib, 7, inst);
	const struct me_class *cls = mib_class_lookup(&g_mib, 7);
	memset(c, 0, sizeof c);
	c[0] = secno;
	memcpy(c + 1, data, n);
	(void)req_frame(q, 0x0702, (u8)(OMCI_ACT_SW_DL_SECTION | (ar ? OMCI_MT_AR : 0)), inst, c, 32);
	if (omci_parse(q, sizeof q, &m) != 0 || !me || !cls)
		return OMCI_MR_PROC_ERR;
	omci_rsp_start(rsp, &m);
	return cls->actions[OMCI_ACT_SW_DL_SECTION](&g_ctx, &g_mib, me, &m, rsp);
}
static void start_content(u8 *c, u8 window, u32 size)
{
	memset(c, 0, 32);
	c[0] = window;
	c[1] = (u8)(size >> 24); c[2] = (u8)(size >> 16); c[3] = (u8)(size >> 8); c[4] = (u8)size;
}
static void end_content(u8 *c, u32 crc, u32 size)
{
	memset(c, 0, 32);
	c[0] = (u8)(crc >> 24); c[1] = (u8)(crc >> 16); c[2] = (u8)(crc >> 8); c[3] = (u8)crc;
	c[4] = (u8)(size >> 24); c[5] = (u8)(size >> 16); c[6] = (u8)(size >> 8); c[7] = (u8)size;
}
static const u8 *data7(u16 inst)
{
	struct me *me = mib_me_find(&g_mib, 7, inst);
	return me ? me->data : NULL;
}
static bool zeros(const u8 *p, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (p[i])
			return false;
	return true;
}
static void image_bytes(u8 *img, u32 n)
{
	for (u32 i = 0; i < n; i++)
		img[i] = (u8)(i * 7u + 3u);
}

/* ================================================================================ the tests */
static void t_sw_registry(void)
{
	const struct me_class *c = omci_me_class_find(7);
	u32 slots = 0;
	expect(c != NULL && c->data_size == OMCID_SWIMAGE_DATA_SIZE && c->nattr == 4, "swimage: class 7 registered, 17 B, 4 attrs");
	if (!c)
		return;
	for (u32 a = 0; a < OMCI_ACTIONS_NUM; a++)
		if (c->actions[a])
			slots |= 1u << a;
	expect(slots == ((1u << OMCI_ACT_GET) | (1u << 19) | (1u << 20) | (1u << 21) | (1u << 22) | (1u << 23)),
	       "swimage: actions = Get + 19..23 only (no Set / Create / Delete — stock2 record 0x46f3a0)");
	for (u32 i = 0; i < c->nattr; i++)
		expect(c->attrs[i].readable && !c->attrs[i].writable, "swimage: every attribute R, none W (model)");
	expect(c->sbc_mask == 0, "swimage: no set-by-create attribute");
	expect((u32)OMCI_RESULT_NO_REPLY > 9u, "swimage: the no-reply sentinel is outside every G.988 result code");
}

static void t_sw_crc(void)
{
	u8 b[200];
	u32 c = 0xFFFFFFFFu;
	image_bytes(b, sizeof b);
	expect(~omcid_swimage_crc_update(0xFFFFFFFFu, b, sizeof b) == crc32_aal5(b, sizeof b),
	       "swimage crc: incremental I.363.5 == crc32_aal5 (one shot)");
	c = omcid_swimage_crc_update(c, b, 31);
	c = omcid_swimage_crc_update(c, b + 31, 100);
	c = omcid_swimage_crc_update(c, b + 131, 69);
	expect(~c == crc32_aal5(b, sizeof b), "swimage crc: chained in 3 chunks == one shot");
	/*@ the table stock2 uses (@0x48205c): T[1] = 0x04c11db7, T[2] = 0x09823b6e */
	expect(omcid_swimage_crc_update(0, (const u8 *)"\x01", 1) == 0x04c11db7u &&
	       omcid_swimage_crc_update(0, (const u8 *)"\x02", 1) == 0x09823b6eu, "swimage crc: stock2's table entries 1 and 2");
}

static void t_sw_mtd(void)
{
	expect(omcid_swimage_running_from_mtd(MTD_IMAGE0_RUNS) == 0, "swimage mtd: \"image1\" partition -> image 0 runs");
	expect(omcid_swimage_running_from_mtd(MTD_IMAGE1_RUNS) == 1, "swimage mtd: \"image0\" partition -> image 1 runs");
	expect(omcid_swimage_running_from_mtd(MTD_SINGLE) == 0, "swimage mtd: neither name -> image 0 (stock2 @0x441956)");
	expect(omcid_swimage_running_from_mtd(NULL) == 0 && omcid_swimage_running_from_mtd("") == 0,
	       "swimage mtd: empty -> image 0");
	/* the header line is skipped (a name in it never counts) and a 17-char name never equals a slot name */
	expect(omcid_swimage_running_from_mtd("x \"image0\"\nmtd0: 1 2 \"image0_and_more_x\"\nmtd1: 1 2 \"image1\"\n") == 0,
	       "swimage mtd: header skipped; a longer name is not \"image0\"");
}

/* boot values, the read order, Get */
static void t_sw_boot(void)
{
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	const u8 *d0, *d1;
	sw_setup(MTD_IMAGE0_RUNS, true);
	d0 = data7(0);
	d1 = data7(1);
	expect(d0 && d1, "swimage boot: the template's 7 0 / 7 1 exist");
	if (!d0 || !d1) {
		sw_done();
		return;
	}
	expect(memcmp(d0, "V5-ABCDEFGHIJK", 14) == 0, "swimage boot: image0 version = the first 14 env bytes");
	expect(d0[14] == 1 && d0[15] == 1 && d0[16] == 1, "swimage boot: image0 committed / active / valid");
	expect(memcmp(d1, "SHORT", 5) == 0 && zeros(d1 + 5, 9), "swimage boot: image1 version zero-padded");
	expect(d1[14] == 0 && d1[15] == 0 && d1[16] == 1, "swimage boot: image1 not committed, not active, valid");
	/*@ stock2 omci_api init 0x441ad8's order (SPEC §1 startup stream) — is_valid is cached before version reads it */
	{
		static const char *const want[6] = { "image0_is_valid", "committed_image", "image0_version",
						     "image1_is_valid", "committed_image", "image1_version" };
		bool ok = S.nread == 6;
		for (u32 i = 0; ok && i < 6; i++)
			ok = strcmp(S.reads[i], want[i]) == 0;
		expect(ok, "swimage boot: env read order = stock2's startup stream");
	}
	expect(S.nmtd == 1, "swimage boot: /proc/mtd read once");
	/* Get all four attributes of instance 1 (generic Get 0x42a44d) */
	memset(c, 0, sizeof c);
	set_be16(c, 0xF000);
	expect(sw_x(OMCI_ACT_GET, 1, c, 2, rsp, &r) > 0 && r.content[0] == 0 && get_be16(r.content + 1) == 0xF000 &&
	       memcmp(r.content + 3, "SHORT", 5) == 0 && zeros(r.content + 8, 9) && r.content[17] == 0 &&
	       r.content[18] == 0 && r.content[19] == 1, "swimage boot: Get 7/1 -> [0, F000, version 14, 0, 0, 1]");
	expect_no_writes("swimage boot");
	sw_done();

	/* image 1 running + committed, image 0 invalid: default version for the invalid slot, no version read for it */
	sw_setup(MTD_IMAGE1_RUNS, true);
	sw_done();
	memset(&S, 0, sizeof S);
	env_put("image0_is_valid", "0");
	env_put("image1_is_valid", "1");
	env_put("committed_image", "1");
	env_put("image0_version", "NEVER-READ-000");
	env_put("image1_version", "IMG1-VERSION-01");
	S.mtd = MTD_IMAGE1_RUNS;
	{
		struct omcid_equip_hooks h;
		struct omcid_swimage_hooks sh;
		u8 v[14], cm, ac, va;
		memset(&h, 0, sizeof h);
		h.env_get = s_env_get;
		omcid_equip_hooks_set(&h);
		memset(&sh, 0, sizeof sh);
		sh.proc_mtd = s_mtd;
		omcid_swimage_hooks_set(&sh);
		expect(omcid_swimage_boot_read() == 0, "swimage boot: read ok");
		expect(omcid_swimage_boot_values(0, v, &cm, &ac, &va) && memcmp(v, OMCID_SWIMAGE_DEFAULT_VERSION, 14) == 0 &&
		       cm == 0 && ac == 0 && va == 0, "swimage boot: invalid image0 -> default version 6BA1896SPE2C05, 0/0/0");
		expect(omcid_swimage_boot_values(1, v, &cm, &ac, &va) && memcmp(v, "IMG1-VERSION-0", 14) == 0 &&
		       cm == 1 && ac == 1 && va == 1, "swimage boot: image1 committed ('1'), active (\"image0\" named), valid");
		expect(S.nread == 5, "swimage boot: an invalid slot's version is never read (5 reads)");
		expect(!omcid_swimage_boot_values(2, v, &cm, &ac, &va), "swimage boot: image 2 does not exist");
	}
	sw_done();

	/* nothing readable: env absent -> invalid / not committed / default version; /proc/mtd unreadable -> status -1,
	 * image 0 reported active (stock2's omci_api init would fail instead — reported to the daemon) */
	memset(&S, 0, sizeof S);
	{
		struct omcid_equip_hooks h;
		struct omcid_swimage_hooks sh;
		u8 v[14], cm, ac, va;
		memset(&h, 0, sizeof h);
		h.env_get = s_env_get;
		omcid_equip_hooks_set(&h);
		memset(&sh, 0, sizeof sh);
		sh.proc_mtd = s_mtd;           /* S.mtd NULL -> -1 */
		omcid_swimage_hooks_set(&sh);
		expect(omcid_swimage_boot_read() == -1, "swimage boot: unreadable /proc/mtd -> status -1");
		expect(omcid_swimage_boot_read() == -1 && S.nmtd == 1, "swimage boot: the snapshot is taken once (status kept)");
		expect(omcid_swimage_boot_values(0, v, &cm, &ac, &va) && memcmp(v, OMCID_SWIMAGE_DEFAULT_VERSION, 14) == 0 &&
		       cm == 0 && ac == 1 && va == 0, "swimage boot: no env -> default version, image 0 active");
		env_put("committed_image", "");   /* an empty value is a failed read (stock2's %64[^\n] needs a character) */
	}
	sw_done();
}

/* Start on the committed / active image -> 3, nothing changes */
static void t_sw_start_refused(void)
{
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	u8 before[OMCID_SWIMAGE_DATA_SIZE];
	u32 st = 9;
	u8 sync;
	sw_setup(MTD_IMAGE0_RUNS, true);
	memcpy(before, data7(0), sizeof before);
	sync = mib_data_sync_get(&g_mib);
	start_content(c, 7, 1000);
	expect(sw_x(OMCI_ACT_SW_DL_START, 0, c, 5, rsp, &r) > 0 && r.content[0] == 3 && r.content[1] == 0 &&
	       r.action == OMCI_ACT_SW_DL_START && r.ak, "swimage start: the active+committed image -> [3, 0] (0x42382a)");
	expect(memcmp(before, data7(0), sizeof before) == 0 && mib_data_sync_get(&g_mib) == sync,
	       "swimage start refused: no attribute change, no data-sync bump");
	expect(omcid_swimage_dl_state(0, &st, NULL, NULL) && st == 0, "swimage start refused: state idle");
	expect_no_writes("swimage start refused");
	sw_done();
}

/* the whole download to the free slot (image 1): Start, AR=0 sections, the AR=1 section, End (6), re-sent End (1),
 * Activate (3), Commit (3) — and not one write */
static void t_sw_download(void)
{
	u8 rsp[OMCI_FRAME_MAX], c[32], img[100];
	struct omci_msg r;
	struct omci_rsp orsp;
	u32 st = 0, bytes = 0, size = 0;
	u8 sync;
	u32 nread0, nmtd0;
	sw_setup(MTD_IMAGE0_RUNS, true);
	nread0 = S.nread;
	nmtd0 = S.nmtd;
	image_bytes(img, sizeof img);
	sync = mib_data_sync_get(&g_mib);
	start_content(c, 7, sizeof img);
	expect(sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r) > 0 && r.content[0] == 0 && r.content[1] == 7 &&
	       zeros(r.content + 2, 30), "swimage start: free slot -> [0, window 7] (window echoed, 0x42385c)");
	expect(data7(1)[16] == 0 && zeros(data7(1), 14), "swimage start: RAM is_valid 0, version zeroed (0x4238e0)");
	expect(data7(1)[14] == 0 && data7(1)[15] == 0, "swimage start: committed / active untouched");
	expect(mib_data_sync_get(&g_mib) == (u8)(sync + 1u), "swimage start: MIB data sync bumped once (0x40c3c8)");
	expect(omcid_swimage_dl_state(1, &st, &bytes, &size) && st == 1 && bytes == 0 && size == sizeof img,
	       "swimage start: downloading, 0 bytes, size 100");
	expect(memcmp(data7(0), "V5-ABCDEFGHIJK", 14) == 0 && data7(0)[16] == 1, "swimage start: image 0 untouched");
	/* three AR = 0 sections: NO reply, nothing staged */
	for (u8 s = 0; s < 3; s++) {
		memset(&orsp, 0, sizeof orsp);
		expect(sw_section_direct(1, false, s, img + 31u * s, 31, &orsp) == OMCI_RESULT_NO_REPLY && orsp.clen == 0,
		       "swimage section AR=0: no reply, no response byte (0x42374e)");
	}
	/* the AR = 1 section through the dispatcher: [0, section number] */
	{
		u8 sc[32];
		memset(sc, 0, sizeof sc);
		sc[0] = 3;
		memcpy(sc + 1, img + 93, 7);       /* the last 7 image bytes, then padding the size bound must drop */
		memset(sc + 8, 0xEE, 24);
		expect(sw_x(OMCI_ACT_SW_DL_SECTION, 1, sc, 32, rsp, &r) > 0 && r.content[0] == 0 && r.content[1] == 3 &&
		       zeros(r.content + 2, 30), "swimage section AR=1: [0, section 3] (0x42378a)");
	}
	expect(omcid_swimage_dl_state(1, &st, &bytes, NULL) && st == 1 && bytes == 100,
	       "swimage section: 100 bytes counted, padding past the size dropped");
	/* End with the right CRC and size -> 6 (busy), then the store is refused: RAM invalid, idle */
	end_content(c, crc32_aal5(img, sizeof img), sizeof img);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 6 && zeros(r.content + 1, 31),
	       "swimage end: CRC + size match -> [6] busy (0x4235c4)");
	expect(omcid_swimage_dl_state(1, &st, NULL, NULL) && st == 0, "swimage end: the refused store leaves it idle");
	expect(data7(1)[16] == 0 && zeros(data7(1), 14), "swimage end: RAM is_valid 0, version zero (callback 0x4236ea)");
	/*@ the OLT re-sends End: 1 (stock2 after its store thread failed: state 0 @0x4234c4) */
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 1, "swimage end re-sent: [1]");
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 3 && zeros(r.content + 1, 31),
	       "swimage activate after the download: [3] (RAM is_valid 0, 0x4232f4)");
	expect(sw_x(OMCI_ACT_SW_COMMIT, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 3,
	       "swimage commit after the download: [3] (0x42319e)");
	expect(data7(1)[14] == 0 && data7(1)[15] == 0 && data7(0)[14] == 1 && data7(0)[15] == 1,
	       "swimage activate/commit: no RAM committed/active change on either instance");
	expect(mib_data_sync_get(&g_mib) == (u8)(sync + 1u), "swimage: only the Start bumped the data sync");
	expect(nread0 == 6 && S.nread == nread0 && S.nmtd == nmtd0 && nmtd0 == 1, "swimage download: no env / mtd read after boot");
	expect_no_writes("swimage download");
	sw_done();
}

static void t_sw_end_paths(void)
{
	u8 rsp[OMCI_FRAME_MAX], c[32], img[62];
	struct omci_msg r;
	struct omci_rsp orsp;
	u32 st = 9;
	sw_setup(MTD_IMAGE0_RUNS, true);
	image_bytes(img, sizeof img);
	/* End with no download in progress -> 1 */
	end_content(c, 0, 0);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 1, "swimage end idle: [1] (0x4234c6)");
	/* bad CRC -> 1, idle */
	start_content(c, 1, sizeof img);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	(void)sw_section_direct(1, false, 0, img, 31, &orsp);
	(void)sw_section_direct(1, false, 1, img + 31, 31, &orsp);
	end_content(c, crc32_aal5(img, sizeof img) ^ 1u, sizeof img);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 1, "swimage end bad CRC: [1] (0x423500)");
	expect(omcid_swimage_dl_state(1, &st, NULL, NULL) && st == 0, "swimage end bad CRC: idle (0x423522)");
	/* right CRC, size differing from the Start's -> 1, idle */
	start_content(c, 1, sizeof img);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	(void)sw_section_direct(1, false, 0, img, 31, &orsp);
	(void)sw_section_direct(1, false, 1, img + 31, 31, &orsp);
	end_content(c, crc32_aal5(img, sizeof img), sizeof img + 1u);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 1, "swimage end wrong size: [1] (0x42352e)");
	expect(omcid_swimage_dl_state(1, &st, NULL, NULL) && st == 0, "swimage end wrong size: idle (0x42354c)");
	/* the RAM committed / active check inside End (0x4234de): -> 3, the state stays 1 */
	start_content(c, 1, sizeof img);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	mib_me_find(&g_mib, 7, 1)->data[OMCID_SWIMAGE_OFF_ACTIVE] = 1;   /* only stock2's Activate could set it */
	end_content(c, crc32_aal5(img, 0), 0);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 3, "swimage end on an active image: [3]");
	expect(omcid_swimage_dl_state(1, &st, NULL, NULL) && st == 1, "swimage end on an active image: state stays 1 (DATA)");
	/* Activate / Commit while downloading -> 6 */
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 6, "swimage activate while busy: [6]");
	expect(sw_x(OMCI_ACT_SW_COMMIT, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 6, "swimage commit while busy: [6]");
	/* a second Start on a downloading image re-checks committed/active: [3], state untouched (stock2 aborts its buffer
	 * but leaves internal+16) */
	start_content(c, 1, 5);
	expect(sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r) > 0 && r.content[0] == 3 &&
	       omcid_swimage_dl_state(1, &st, NULL, NULL) && st == 1, "swimage restart on an active image: [3], state kept");
	expect_no_writes("swimage end paths");
	sw_done();
}

/*@ Activate / Commit of a VALID idle image (no download): stock2 would write SRAM + committed_image and answer 0 —
 * OMCID-FIX(swdl no activate) / OMCID-FIX(swdl no commit): 3, nothing written, nothing changed */
static void t_sw_activate_valid(void)
{
	u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u8 b0[OMCID_SWIMAGE_DATA_SIZE], b1[OMCID_SWIMAGE_DATA_SIZE];
	u8 sync;
	sw_setup(MTD_IMAGE0_RUNS, true);
	memcpy(b0, data7(0), sizeof b0);
	memcpy(b1, data7(1), sizeof b1);
	sync = mib_data_sync_get(&g_mib);
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 3,
	       "swimage activate a valid idle image: [3] (swdl no activate; stock2 0x44175c would commit)");
	expect(sw_x(OMCI_ACT_SW_COMMIT, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 3,
	       "swimage commit a valid idle image: [3] (swdl no commit; stock2 0x4417e0 would commit)");
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 0, NULL, 0, rsp, &r) > 0 && r.content[0] == 3 &&
	       sw_x(OMCI_ACT_SW_COMMIT, 0, NULL, 0, rsp, &r) > 0 && r.content[0] == 3,
	       "swimage activate / commit the running image: [3]");
	expect(memcmp(b0, data7(0), sizeof b0) == 0 && memcmp(b1, data7(1), sizeof b1) == 0 &&
	       mib_data_sync_get(&g_mib) == sync, "swimage activate / commit: no attribute change, no data-sync bump");
	expect_no_writes("swimage activate valid");
	sw_done();
}

/* extended (0x0B) frames: the content lengths stock2 sets */
static void t_sw_extended(void)
{
	u8 rsp[OMCI_FRAME_MAX], c[64];
	struct omci_msg r;
	u32 bytes = 0;
	sw_setup(MTD_IMAGE0_RUNS, true);
	start_content(c, 1, 10);
	expect(sw_x_ext(OMCI_ACT_SW_DL_START, 1, c, 2, rsp, &r) > 0 && r.extended && r.content_len == 3 &&
	       r.content[0] == 1 && r.content[1] == 0 && r.content[2] == 0, "swimage ext start short: len 3 [1,0,0] (0x4237ea)");
	expect(sw_x_ext(OMCI_ACT_SW_DL_START, 0, c, 5, rsp, &r) > 0 && r.content_len == 3 && r.content[0] == 3 &&
	       r.content[1] == 0, "swimage ext start active image: len 3 [3,0,0]");
	expect(sw_x_ext(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r) > 0 && r.content_len == 3 && r.content[0] == 0 &&
	       r.content[1] == 4 && r.content[2] == 0, "swimage ext start: len 3 [0, 4, 0] (window forced 4, 0x42387e)");
	{
		u8 s[11];
		for (u32 i = 0; i < sizeof s; i++)
			s[i] = (u8)(i + 1u);
		s[0] = 0;                                    /* section 0, then 10 image bytes 2..11 */
		expect(sw_x_ext(OMCI_ACT_SW_DL_SECTION, 1, s, sizeof s, rsp, &r) > 0 && r.content_len == 2 &&
		       r.content[0] == 0 && r.content[1] == 0, "swimage ext section: len 2 [0, 0] (0x423764)");
		expect(omcid_swimage_dl_state(1, NULL, &bytes, NULL) && bytes == 10, "swimage ext section: content_len-1 bytes");
		end_content(c, crc32_aal5(s + 1, 10), 10);
	}
	expect(sw_x_ext(OMCI_ACT_SW_DL_END, 1, c, 4, rsp, &r) > 0 && r.content_len == 2 && r.content[0] == 1 &&
	       r.content[1] == 0, "swimage ext end short: len 2 [1, 0] (0x4234a8)");
	expect(sw_x_ext(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content_len == 2 && r.content[0] == 6,
	       "swimage ext end: len 2 [6, 0]");
	expect(sw_x_ext(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content_len == 1 && r.content[0] == 3,
	       "swimage ext activate: len 1 [3] (0x4232ce)");
	expect(sw_x_ext(OMCI_ACT_SW_COMMIT, 1, NULL, 0, rsp, &r) > 0 && r.content_len == 1 && r.content[0] == 3,
	       "swimage ext commit: len 1 [3] (0x42316e)");
	expect_no_writes("swimage extended");
	sw_done();
}

/* the 900000 ms timeout (0x423922), evaluated at the next action; no clock hook = never armed */
static void t_sw_timeout(void)
{
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	u32 st = 9;
	sw_setup(MTD_IMAGE0_RUNS, true);
	S.clock = 5000000u;
	start_content(c, 1, 0);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	S.clock += (u64)OMCID_SWIMAGE_TIMEOUT_MS * 1000u - 1u;
	end_content(c, crc32_aal5(c, 0), 0);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 6, "swimage timeout: 1 us early -> End proceeds [6]");
	start_content(c, 1, 0);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	S.clock += (u64)OMCID_SWIMAGE_TIMEOUT_MS * 1000u;
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 3 &&
	       omcid_swimage_dl_state(1, &st, NULL, NULL) && st == 0, "swimage timeout: expired -> idle (Activate [3], not [6])");
	end_content(c, crc32_aal5(c, 0), 0);
	expect(sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r) > 0 && r.content[0] == 1, "swimage timeout: expired -> End [1]");
	expect_no_writes("swimage timeout");
	sw_done();

	sw_setup(MTD_IMAGE0_RUNS, false);          /* no clock hook */
	start_content(c, 1, 0);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	S.clock += 10ull * OMCID_SWIMAGE_TIMEOUT_MS * 1000u;
	expect(sw_x(OMCI_ACT_SW_ACTIVATE, 1, NULL, 0, rsp, &r) > 0 && r.content[0] == 6,
	       "swimage timeout: no clock hook -> never expires (Activate [6])");
	expect_no_writes("swimage no clock");
	sw_done();
}

/* MIB-Reset: the download state goes, the BOOT values come back — without reading the env or /proc/mtd again, even
 * when both changed since boot (stock2's static copies 0x4a3724 / 0x4a3710) */
static void t_sw_mib_reset(void)
{
	u8 rsp[OMCI_FRAME_MAX], c[32], img[31];
	struct omci_msg r;
	struct omci_rsp orsp;
	u32 st = 9;
	sw_setup(MTD_IMAGE0_RUNS, true);
	image_bytes(img, sizeof img);
	start_content(c, 1, sizeof img);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);
	(void)sw_section_direct(1, false, 0, img, sizeof img, &orsp);
	end_content(c, crc32_aal5(img, sizeof img), sizeof img);
	(void)sw_x(OMCI_ACT_SW_DL_END, 1, c, 8, rsp, &r);
	start_content(c, 1, 99);
	(void)sw_x(OMCI_ACT_SW_DL_START, 1, c, 5, rsp, &r);    /* a download left in progress */
	expect(data7(1)[16] == 0 && zeros(data7(1), 14), "swimage reset: before — RAM invalid");
	/* the world changes after boot (another writer) */
	env_put("image1_is_valid", "0");
	env_put("image1_version", "CHANGED-AFTER-");
	env_put("committed_image", "1");
	S.mtd = MTD_IMAGE1_RUNS;
	S.nread = 0;
	S.nmtd = 0;
	expect(xfer(&g_ctx, &g_mib, 0x0710, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0, rsp, &r) == 0 && r.content[0] == 0,
	       "swimage reset: MIB-Reset answered 0");
	/*@ the MIB-Reset re-runs OTHER groups' inits (ONU-G reads its vendor id through the EEPROM ioctl seam): the recorders
	 * restart for what follows (an env write is impossible: no hook since TASKS #632 (b)) */
	S.nreboot = S.ndefer = S.nsfp = S.nuni = 0;
	g_cap.total = g_cap.n = 0;
	expect(omcid_swimage_dl_state(1, &st, NULL, NULL) && st == 0, "swimage reset: the download state is dropped");
	/* the template loader re-creates 7 0 / 7 1 (ours: not built yet — done here as it will) */
	(void)mib_me_create(&g_mib, 7, 0, NULL);
	(void)mib_me_create(&g_mib, 7, 1, NULL);
	expect(data7(1) && memcmp(data7(1), "SHORT", 5) == 0 && zeros(data7(1) + 5, 9) && data7(1)[14] == 0 &&
	       data7(1)[15] == 0 && data7(1)[16] == 1, "swimage reset: image1 back to its BOOT values (valid, SHORT)");
	expect(data7(0) && memcmp(data7(0), "V5-ABCDEFGHIJK", 14) == 0 && data7(0)[14] == 1 && data7(0)[15] == 1 &&
	       data7(0)[16] == 1, "swimage reset: image0 back to its BOOT values");
	expect(S.nread == 0 && S.nmtd == 0, "swimage reset: neither the env nor /proc/mtd is read again");
	{
		u32 bytes = 1;
		expect(omcid_swimage_dl_state(1, &st, &bytes, NULL) && st == 0 && bytes == 0, "swimage reset: fresh, idle");
	}
	expect_no_writes("swimage mib reset");
	sw_done();
}

OMCID_UTEST(t_sw_registry);
OMCID_UTEST(t_sw_crc);
OMCID_UTEST(t_sw_mtd);
OMCID_UTEST(t_sw_boot);
OMCID_UTEST(t_sw_start_refused);
OMCID_UTEST(t_sw_download);
OMCID_UTEST(t_sw_end_paths);
OMCID_UTEST(t_sw_activate_valid);
OMCID_UTEST(t_sw_extended);
OMCID_UTEST(t_sw_timeout);
OMCID_UTEST(t_sw_mib_reset);
