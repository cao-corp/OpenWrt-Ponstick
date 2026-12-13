/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_me_swimage.c — the "swimage" handler group of OUR omcid (TASKS #375; TASKS #622, DECISIONS D36): ME 7 Software
 * image and the five software-download actions (Start 19, Download Section 20, End 21, Activate 22, Commit 23).
 *
 * Decode: port_scoping/omcid_build/SPEC_swdownload.md, re-read against stock2's omcid (md5 5a40144b) for every response byte
 * below; each stock2 VA is DATA from port_scoping/scripts/mips16_dis.py (re-derived 2026-10-15 for the store path: End
 * 0x4233d8, its state-3 arm 0x4234c8, the store callback 0x423670, the image check 0x440cc0, the window read 0x440bf8,
 * Activate 0x423294 / 0x44175c, Commit 0x423134). Interface and the two modes: omcid_swimage.h.
 *
 * ⛔ THE SAFETY PROPERTY (D36: the guard STAYS — DEVIATIONS §G "OLT firmware guard", TASKS #485; CLAUDE.md "do not undo"):
 * an OLT-pushed image is never written to a flash slot, the U-Boot env or /overlay; nothing is activated, committed or
 * executed for real. This file has no write path of any kind: the #pragma GCC poison after the includes makes every write /
 * exec / ioctl primitive a COMPILE ERROR here; its only effects are the hooks of omcid_swimage.h, and the daemon's side of
 * the WRITING ones (omcid_sys_swdl.c) opens only omcid_swdl_path_ok()'s paths: the RAM capture under /tmp/olt_fw, the
 * pretence file, two RAM status files. test/omcid_test_swimage.c pins at run time that a whole download + Activate +
 * Commit reaches no other seam (env write, reboot, EEPROM, UNI lock, a driver ioctl other than the test mode).
 *
 * THE MODES (omcid_swimage.h):
 *   REFUSE = TASKS #375's read-only ME 7, unchanged: stock2-on-our-kernel's answers (its store fails: no /proc/flashinfo).
 *     Every arm of that mode below is the #375 code; the markers swdl no image buffer / swdl no env write / swdl no store /
 *     swdl no activate / swdl no commit name its divergences from stock2.
 *   PRETEND (the default) = the vendor's unit, as far as the OLT can tell: the download runs, the store "succeeds"
 *     (End 6, the re-sent End 0: stock2's state 3 arm), Activate / Commit answer 0 and ME 7 then reports the image as the
 *     vendor's unit would after its reboot — OMCID-FIX(swdl capture) and OMCID-FIX(swdl pretend) at their sites.
 *
 * WHERE THE SECTION BYTES COME FROM (PRETEND). stock2 runs mod_onu's OMCI download TEST MODE (FIO_ONU_TEST_MODE_SET
 * "omci_download_enable=1", 0x4343ac — issued by omcid_startup.c in PRETEND mode): the driver keeps every AR = 0 section
 * itself and, at the window's AR = 1 section, publishes the window in /proc/driver/onu/gpe_omci_dl_data, which stock2 reads
 * (0x440bf8). OUR mod_onu has both since 999zzzzy9 / 999zzzzgg (W425; oracle onu_gpe_omci_handle @0x2a0b8, the proc reader
 * anon@0x4b834): source DRIVER. The driver's accumulator assumes the BASELINE layout (W425 §1.1: ds_buffer[12] section
 * number, 31 bytes per section) — so for an EXTENDED Start ours switches the test mode OFF and takes each section from its
 * message (source MESSAGE); so it does when no test mode could be set, or when an AR = 0 section reaches omcid anyway.
 *
 * Tags: DATA = read from the binary (VA cited) or the model JSON; INFERENCE = ours.
 */
#include "omcid_swimage.h"
#include "omcid_equip.h"
#include "omcid_oltreq.h"
#include "omcid_fwver.h"
#include "omcid_swstream.h"     /*@ W1451 FWC: the stream out while it arrives */
#include "omcid_fwfmt.h"   /*@ W1451 FWB: the container table + the shape scan */
#include "omcid_config.h"   /* the configured software version */ /*@ TASKS #621 */
#include "omcid_persona.h"  /* a template device's presented images */ /*@ TASKS #736 */
#include "str/str.h"
#include "sha256/sha256.h"
#include "io/io.h"
#include "proc/proc.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

/* ⛔ No write, exec or ioctl primitive may appear below this line (the safety property in the header above): */
#pragma GCC poison system popen execl execlp execle execv execvp execve fork vfork posix_spawn posix_spawnp
#pragma GCC poison fopen freopen open openat creat write pwrite fwrite unlink rename truncate ftruncate ioctl
#pragma GCC poison io_write_all io_write_str io_pwrite_all io_replace_file
#pragma GCC poison mkdir mkfifo rmdir fchmod chmod fsync sync
#pragma GCC poison proc_spawn kill mmap socket io_read_file
#pragma GCC poison omci_api_issue omci_api_issue_optic omci_api_issue_fd dev_issue dev_issue_optic dev_ctl env_set reboot

/* ================================================================================ hooks, mode, boot snapshot */
static struct omcid_swimage_hooks g_hooks;
static u32 g_mode = OMCID_SWDL_PRETEND;
static s32 g_tm = -1;                /* the driver's download test mode as we last set it: -1 unknown, 0 off, 1 on */

void omcid_swimage_hooks_set(const struct omcid_swimage_hooks *h)
{
	if (h)
		g_hooks = *h;
	else
		memset(&g_hooks, 0, sizeof g_hooks);
}

void omcid_swimage_mode_set(u32 mode) { g_mode = mode == OMCID_SWDL_REFUSE ? OMCID_SWDL_REFUSE : OMCID_SWDL_PRETEND; }
u32  omcid_swimage_mode(void) { return g_mode; }
static bool pretend(void) { return g_mode == OMCID_SWDL_PRETEND; }

void omcid_swimage_test_mode_note(bool on, int rc)
{
	g_tm = rc == 0 ? (on ? 1 : 0) : -1;
}

static struct swim_boot {
	bool taken;
	int  status;                                   /* 0, or < 0 when /proc/mtd could not be read */
	u8   version[2][OMCID_SWIMAGE_VERSION_LEN];    /* the values ME 7 serves (the pretence laid over the real ones) */
	u8   committed[2], active[2], valid[2];
	u8   rversion[2][OMCID_SWIMAGE_VERSION_LEN];   /* the REAL ones (env + /proc/mtd) */
	u8   rcommitted[2], ractive[2], rvalid[2];
} g_boot;

static struct omcid_swdl_pretend g_pr;   /* the pretence in force (PRETEND mode) */
static u32 g_olt;                        /* bit i: instance i's RAM data holds an OLT-pushed version */
static struct { u8 sha[32]; u32 size; } g_img[2];   /* the stored download per instance (the pretence's information) */

/* stock2's env read 0x440850: popen("fw_printenv <name> 2>&-"), fread 65 B, sscanf "%*[^=]=%64[^\n]" — 0 on a match, -1
 * when the variable is absent or empty (the scan needs >= 1 character). Ours: the equipment group's READ hook; NULL or a
 * non-zero return or an empty value = that same failure. */
static int env_read(const char *name, char *buf, u32 cap)
{
	const struct omcid_equip_hooks *h = omcid_equip_hooks_get();
	int r;
	memset(buf, 0, cap);
	if (!h->env_get)
		return OMCID_ENV_ABSENT;
	r = h->env_get(h->user, name, buf, cap);
	buf[cap - 1] = 0;
	if (r != 0)
		return r;
	return buf[0] ? 0 : OMCID_ENV_ABSENT;
}

/*@ 0x441a20 is_valid: env imageN_is_valid; a failed read -> 0; else value[0] == '1' (DATA: cmpi 49 @0x441a54). */
static u8 boot_valid(u32 img)
{
	char v[65];
	if (env_read(img ? "image1_is_valid" : "image0_is_valid", v, sizeof v) != 0)
		return 0;
	return v[0] == '1';
}

/*@ 0x4419d0 is_committed: env committed_image; a failed read -> 0; else ('0' and image 0) or ('1' and image 1) (DATA:
 * cmpi 49 @0x441a00, cmpi 48 @0x441a0a; only the first character is tested). */
static u8 boot_committed(u32 img)
{
	char v[65];
	if (env_read("committed_image", v, sizeof v) != 0)
		return 0;
	return (v[0] == '0' && img == 0) || (v[0] == '1' && img == 1);
}

/*@ 0x441a6c version: is_valid (cached) false or a failed env read -> "6BA1896SPE2C05"; else the first 14 bytes of env
 * imageN_version (DATA: memcpy 14 @0x441ab8). A shorter value: stock2 copies its stack buffer past the NUL (undefined
 * bytes); ours pads with zeros (INFERENCE — the defined form of the same string). */
static void boot_version(u32 img, u8 valid, u8 out[OMCID_SWIMAGE_VERSION_LEN])
{
	char v[65];
	memset(out, 0, OMCID_SWIMAGE_VERSION_LEN);
	if (!valid || env_read(img ? "image1_version" : "image0_version", v, sizeof v) != 0) {
		memcpy(out, OMCID_SWIMAGE_DEFAULT_VERSION, OMCID_SWIMAGE_VERSION_LEN);
		return;
	}
	for (u32 i = 0; i < OMCID_SWIMAGE_VERSION_LEN && v[i]; i++)
		out[i] = (u8)v[i];
}

u32 omcid_swimage_running_from_mtd(const char *text)
{
	/*@ stock2 0x4418b8: fopen("/proc/mtd"), skip the header line ("%*s %*s %*s %*s\n" @0x48f40c), then per entry
	 * fscanf `%*[^:]: %*s %*s "%16[^"]"` (@0x48f6bc): the first name equal to "image0" -> image 1 runs (@0x44193a), to
	 * "image1" -> image 0 runs (@0x441940); a scan that matches nothing more ends the walk -> image 0 runs (@0x441956).
	 * U-Boot names the booting slot "linux" and the other one by its slot name (CLAUDE.md, addmtdparts0/1). */
	const char *p = text ? strchr(text, '\n') : NULL;
	while (p && *p) {
		const char *q, *e;
		char name[17];
		u32 n = 0;
		p++;                                              /* the start of an entry line */
		q = strchr(p, ':');
		if (!q)
			break;
		q = strchr(q, '"');
		if (!q)
			break;
		q++;
		e = q;
		while (*e && *e != '"' && n < 16)
			name[n++] = *e++;
		name[n] = 0;
		if (str_eq(name, "image0"))
			return 1;
		if (str_eq(name, "image1"))
			return 0;
		p = strchr(e, '\n');
	}
	return 0;
}

/*@ OMCID-FIX(identity active image), the pretence half (W1294 follow-up): the ME 7 picture a pretence is MADE ON and checked
 * against — the picture presented WITHOUT a pretence: a device's ME 7 picture or an identity's (its flags, and the identity's
 * version text per instance), else the real slots (the module's own picture). stock2 keeps no pretence; until W1294 the basis was
 * always the REAL state, so under an identity our own sysupgrade (the real slot flips) dropped the OLT's last Activate and the OLT
 * activated again. Now an identity's pretence survives a change of our real slots and is dropped only when the identity's
 * versions change or the identity goes (the presented picture differs); the module's own picture still drops it at a real
 * upgrade or slot switch. Called before pretend_overlay lays the pretence over g_boot. */
static void presented_basis(struct omcid_swdl_pretend *b)
{
	const struct omcid_ident *id = omcid_ident_get();
	b->basis_active = g_boot.active[1];
	b->basis_committed = g_boot.committed[1];
	for (u32 i = 0; i < 2; i++) {
		b->basis_valid[i] = g_boot.valid[i];
		memcpy(b->basis_ver[i], id && id->sw_set[i] ? id->sw[i] : g_boot.version[i], OMCID_SWIMAGE_VERSION_LEN);
	}
}
static struct omcid_swdl_pretend g_basis;   /* presented_basis() of the snapshot in force (taken at each boot / reboot read) */

/*@ ⛔ OMCID-FIX(swdl activate keeps commit) (W1462 SW; the owner, 2026-12-07: "yep I agree we try to be indistinguishable"): the
 * model in force states whether its ONT's Activate leaves the commit where it was — the behaviour activate_keeps_commit, CIG's
 * MecMgr in all three G-010G-R builds (W868 §6: MEC_SetNextActiveImg @0x43cd44 hands mec_CfgActiveCommitImg the activated row as
 * the next active and the row already committed as the commit; AOCK55 / AOCK67 instruction-identical, W1462 SW §1). Off — every
 * other identity — the Activate also commits, as stock2's (0x4417a6 fw_setenv committed_image). Never a family name compared. */
static bool keeps_commit(void) { return omcid_persona_quirk(OMCID_PQ_ACTIVATE_KEEPS_COMMIT); }

/* the kernel's boot id now (the boot_id hook): false = not known */
static bool boot_now(u8 out[16])
{
	return g_hooks.boot_id && g_hooks.boot_id(g_hooks.user, out) == 0;
}

/* PRETEND: lay a persisted pretence over the presented snapshot — unless the picture it was made on moved under it */
static void pretend_overlay(void)
{
	struct omcid_swdl_pretend p;
	bool same;
	if (!g_hooks.pretend_load || g_hooks.pretend_load(g_hooks.user, &p) != 0 || !p.valid)
		return;
	if (!pretend()) {
		omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] software image: an OLT-image pretence is stored, but "
				 "gpon.onu.olt_fw_download is refuse: ME 7 reports the images without it");
		return;
	}
	same = p.basis_active == g_basis.basis_active && p.basis_committed == g_basis.basis_committed &&
	       p.basis_valid[0] == g_basis.basis_valid[0] && p.basis_valid[1] == g_basis.basis_valid[1] &&
	       memcmp(p.basis_ver[0], g_basis.basis_ver[0], OMCID_SWIMAGE_VERSION_LEN) == 0 &&
	       memcmp(p.basis_ver[1], g_basis.basis_ver[1], OMCID_SWIMAGE_VERSION_LEN) == 0;
	if (!same) {
		/* the picture it was made on changed since the OLT's activate (the identity's versions, the identity itself, or — with
		 * no identity version — the unit's own slots): the pretence would now hide that change */
		omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] software image: the OLT-image pretence is dropped — the images it was "
				 "made on changed since (the identity's software versions, or the module's own firmware slots)");
		if (g_hooks.pretend_save)
			(void)g_hooks.pretend_save(g_hooks.user, NULL);
		return;
	}
	/*@ OMCID-FIX(swdl activate keeps commit): an activation the OLT never committed lasts until the UNIT restarts — then it boots
	 * its committed image (stock2: U-Boot boots committed_image, /proc/mtd names it; CIG: mec_InitMib's committed = (active ==
	 * commit), W868 §6). Another boot id than the activation's, or a record without one (written before W1462 SW), = that
	 * restart: the committed image runs, and the record says so from now on. No boot id readable = kept as written. */
	if (p.active != p.committed) {
		u8 now[16];
		if (boot_now(now) && (!p.boot_set || memcmp(now, p.boot, sizeof now) != 0)) {
			omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] software image: the module restarted since the OLT activated image %u "
					 "without committing it — image %u, the committed one, runs again (as the ONT boots it)", p.active,
					 p.committed);
			p.active = p.committed;
			p.boot_set = false;
			memset(p.boot, 0, sizeof p.boot);
			/* nothing of the OLT's left to present (no image of its own, the slots the picture's own): the record goes */
			if (!p.over && (p.active == 1u) == (g_basis.basis_active != 0) && (p.committed == 1u) == (g_basis.basis_committed != 0)) {
				if (g_hooks.pretend_save)
					(void)g_hooks.pretend_save(g_hooks.user, NULL);
				return;
			}
			if (g_hooks.pretend_save)
				(void)g_hooks.pretend_save(g_hooks.user, &p);
		}
	}
	g_pr = p;
	for (u32 img = 0; img < 2; img++) {
		g_boot.active[img] = p.active == img;
		g_boot.committed[img] = p.committed == img;
		if (p.over & (1u << img)) {
			memcpy(g_boot.version[img], p.ver[img], OMCID_SWIMAGE_VERSION_LEN);
			g_boot.valid[img] = 1;
			memcpy(g_img[img].sha, p.sha256[img], 32);
			g_img[img].size = p.size[img];
		}
	}
	omcid_oltreq_pretend(&g_pr);
	omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] software image: the OLT-image pretence is in force — ME 7 reports image %u "
			 "running, image %u committed (the unit really runs image %u; nothing was installed)", p.active,
			 p.committed, g_boot.ractive[1] ? 1u : 0u);
}

int omcid_swimage_boot_read(void)
{
	char mtd[2048];
	long n = -1;
	u32 running = 0;
	if (g_boot.taken)
		return g_boot.status;
	memset(&g_boot, 0, sizeof g_boot);
	g_boot.taken = true;
	if (g_hooks.proc_mtd) {
		memset(mtd, 0, sizeof mtd);
		n = g_hooks.proc_mtd(g_hooks.user, mtd, sizeof mtd);
		mtd[sizeof mtd - 1] = 0;
	}
	if (n < 0)
		g_boot.status = -1;                           /* stock2: is_active returns -1, omci_api init fails */
	else
		running = omcid_swimage_running_from_mtd(mtd);
	/* the order of stock2's omci_api init 0x441ad8: per image is_valid, is_committed, is_active, version */
	for (u32 img = 0; img < 2; img++) {
		g_boot.rvalid[img] = boot_valid(img);
		g_boot.rcommitted[img] = boot_committed(img);
		g_boot.ractive[img] = running == img;
		boot_version(img, g_boot.rvalid[img], g_boot.rversion[img]);
		g_boot.valid[img] = g_boot.rvalid[img];
		g_boot.committed[img] = g_boot.rcommitted[img];
		g_boot.active[img] = g_boot.ractive[img];
		memcpy(g_boot.version[img], g_boot.rversion[img], OMCID_SWIMAGE_VERSION_LEN);
	}
	/*@ OMCID-FIX(identity active image) (W1294, Tersine's r682 report): an identity's software version (the owner's
	 * omcid_version, else the base's sample) is the version the ONT RUNS — image 0 presents it, so image 0 is presented running
	 * and committed, image 1 neither; the slot OUR firmware boots from stays out of the identity. stock2 (0x441ad8) presents the
	 * real slot flags, and on this module the real slot flips with every upgrade (install.sh writes the free slot): booted from
	 * image 1, ME 7 told the OLT the ONT ran the SECOND version (omcid_version2), and his OLT activated image 0 to bring back the
	 * version it wanted (the pretence record: image 0 running + committed, no image of its own). A base with an ME 7 picture
	 * (sw_images) presents its OEM's flags: the cells in force are laid over this below; the module's own identity (no version
	 * text) keeps the real ones, as stock2; an OLT pretence is still laid over this below. Every flag is the identity's (W1296
	 * review): image 1 presents the identity's second version (or the first again), so it is valid too, whatever the other flash
	 * slot holds (invalid, or no second slot). */
	{
		const struct omcid_ident *id = omcid_ident_get();
		if (id && id->sw_set[0]) {
			g_boot.committed[0] = g_boot.active[0] = g_boot.valid[0] = 1;
			g_boot.committed[1] = g_boot.active[1] = 0;
			g_boot.valid[1] = 1;
		}
	}
	/*@ TASKS #736: a template device PRESENTS its OEM's images (the FGW6: image 1 3HDMSW00000000 committed + active, image 0
	 * valid, neither, its version 14 bytes of its RAM — W1062 #67 / #69): the presented picture the pretence lays itself over,
	 * as over the real one; the real values (r*) stay what the pretence's basis and every log line read. W1334 §5.6 (part O2):
	 * EACH FLAG IS THE CELL IN FORCE (the cell loop: the owner's custom profile's 7.I.2-4, else the model's picture), laid over the
	 * unit's own picture above flag by flag — the value ME 7 STARTS with at the MIB build; the download's state machine (an OLT's
	 * Activate / Commit, the pretence) moves it afterwards as it moves any flag */
	for (u32 img = 0; img < 2; img++) {
		struct omcid_persona_swimg ps;
		memcpy(ps.version, g_boot.version[img], OMCID_SWIMAGE_VERSION_LEN);
		ps.committed = g_boot.committed[img];
		ps.active = g_boot.active[img];
		ps.valid = g_boot.valid[img];
		if (!omcid_persona_swimage(img, &ps))
			continue;
		memcpy(g_boot.version[img], ps.version, OMCID_SWIMAGE_VERSION_LEN);
		g_boot.committed[img] = ps.committed;
		g_boot.active[img] = ps.active;
		g_boot.valid[img] = ps.valid;
	}
	presented_basis(&g_basis);
	if (g_boot.status == 0)
		pretend_overlay();
	return g_boot.status;
}

/* the in-process re-registration takes the snapshot AGAIN, as
 * the omcid start it replaces did — the env + /proc/mtd, then the pretence file laid over it (an OLT Activate since the last
 * start is now reported as running; a pretence forgotten by the user — rpcd olt_fw_forget — is gone). Only the
 * re-registration calls it: an OLT's MIB-Reset keeps the boot values (stock2's static copies, above). */ /*@ TASKS #620 (D36: "a re-registration stands in for the reboot") */
int omcid_swimage_reboot_read(void)
{
	memset(&g_boot, 0, sizeof g_boot);
	memset(&g_pr, 0, sizeof g_pr);
	memset(g_img, 0, sizeof g_img);
	omcid_oltreq_pretend(NULL);
	return omcid_swimage_boot_read();
}

bool omcid_swimage_boot_values(u32 img, u8 version[OMCID_SWIMAGE_VERSION_LEN], u8 *committed, u8 *active, u8 *valid)
{
	if (img > 1)
		return false;
	(void)omcid_swimage_boot_read();
	if (version)
		memcpy(version, g_boot.version[img], OMCID_SWIMAGE_VERSION_LEN);
	if (committed)
		*committed = g_boot.committed[img];
	if (active)
		*active = g_boot.active[img];
	if (valid)
		*valid = g_boot.valid[img];
	return true;
}

bool omcid_swimage_real_values(u32 img, u8 version[OMCID_SWIMAGE_VERSION_LEN], u8 *committed, u8 *active, u8 *valid)
{
	if (img > 1)
		return false;
	(void)omcid_swimage_boot_read();
	if (version)
		memcpy(version, g_boot.rversion[img], OMCID_SWIMAGE_VERSION_LEN);
	if (committed)
		*committed = g_boot.rcommitted[img];
	if (active)
		*active = g_boot.ractive[img];
	if (valid)
		*valid = g_boot.rvalid[img];
	return true;
}

/*@ ================================================================================ the download state
 * stock2 keeps it in each ME 7 instance's 24-byte internal block (malloc'd by me_init @0x422f92): +0 window, +4 image size,
 * +8 running CRC, +12 timer, +16 state, +20 offset. States: 0 idle, 1 downloading, 2 storing, 3 stored. REFUSE has 0 and 1
 * (the store never happens); PRETEND has 0, 1 and 3 (ours stores at once inside End: no state 2). */
#define SWIM_IDLE        0u
#define SWIM_DOWNLOADING 1u
#define SWIM_STORED      3u
#define SWIM_TAIL        166u       /* stock2 reads the image's last 166 bytes: 24 B at size-166, the version at size-142 */
static struct swim_dl {
	u32 state;
	u8  window;
	u32 size;          /* the image size the Start announced */
	u32 crc;           /*@ running I.363.5 CRC, initial 0xFFFFFFFF (stock2 internal+8 = -1 @0x423888) */
	u32 bytes;         /* section bytes taken (internal+20), never past size */
	bool armed;        /* the 15-min timer */
	u64 deadline_us;
	/* PRETEND */
	bool extended;
	u8  src;           /* OMCID_SWDL_SRC_* */
	bool capturing;    /* this download owns the capture file (keep it while every check passes) */
	bool said_ar0;     /* the "AR = 0 sections reach omcid" line was logged */
	struct sha256 sha;
	u8  head[64];
	u8  tail[SWIM_TAIL];
	/*@ W1451 FWB: what the instance held before the Start invalidated it — an image stored without a version keeps it */
	u8  prev_ver[OMCID_SWIMAGE_VERSION_LEN];
	bool prev_olt;
} g_dl[2];
static struct omcid_swdl_status g_st;     /* the newest download's record (the document) */
static s32 g_cap_owner = -1;              /* the instance whose download writes the capture file, -1 none */
/* the capture FILE omcid made, for the memory rule's pressure release (omcid_swimage.h) */
#define CAPF_NONE 0u
#define CAPF_PART 1u                      /* being written: OMCID_SWDL_CAPTURE_PART, owned by g_cap_owner */
#define CAPF_FILE 2u                      /* complete: OMCID_SWDL_CAPTURE_FILE */
static u8  g_cap_file;
static u32 g_cap_gen;                     /* the g_st.gen of the download the file belongs to */
/*@ ⛔ OMCID-FIX(swdl stream version) (W850, 2026-10-22): the End's version reader 2 runs ON THE STREAM — a bounded window of the
 * bytes as they arrive (omcid_fwver.h "reader 2 ON THE STREAM", ~48 KiB whatever the image's size), fed by take() for the newest
 * Start's instance — so the version, and with it every answer the OLT gets, no longer depends on the memory rule keeping the
 * copy. ONE stream, like the ONE capture: a Start takes it over */
static struct omcid_fwver_stream g_fs;
static s32 g_fs_owner = -1;               /* the instance whose download feeds g_fs, -1 none */
/*@ W1451 FWB: the container formats' tail and the shape scan, fed beside g_fs by the same owner (omcid_fwfmt.h) */
static struct omcid_fwfmt_scan g_fx;
/*@ W1451 FWB: gpon.onu.olt_fw_version — the owner's version for the instance the last download filled (NUL-padded; [0] 0 = none).
 * It wins over a read one, at the End and when it is set later (omcid_swimage_owner_version) */
static u8 g_owner_ver[OMCID_SWIMAGE_VERSION_LEN];
static void swimage_present(const struct me *me, u8 *data);
static u64 g_mem_next_ms;                 /* the tick's next MemAvailable read, CLOCK_MONOTONIC ms (0: not scheduled) */

bool omcid_swimage_dl_state(u32 img, u32 *state, u32 *bytes, u32 *size)
{
	if (img > 1)
		return false;
	if (state)
		*state = g_dl[img].state;
	if (bytes)
		*bytes = g_dl[img].bytes;
	if (size)
		*size = g_dl[img].size;
	return true;
}

void omcid_swimage_dl_status(struct omcid_swdl_status *st)
{
	if (st)
		*st = g_st;
}

u32 omcid_swimage_crc_update(u32 crc, const u8 *p, u32 n)
{
	/*@ stock2 0x4336b4: crc = (crc << 8) ^ T[(crc >> 24) ^ byte], T = the MSB-first 0x04C11DB7 table @0x48205c (T[1] =
	 * 0x04c11db7). Computed bitwise here (no table): the same function. */
	for (u32 i = 0; i < n; i++) {
		crc ^= (u32)p[i] << 24;
		for (int b = 0; b < 8; b++)
			crc = (crc & 0x80000000u) ? (crc << 1) ^ 0x04C11DB7u : crc << 1;
	}
	return crc;
}

/* the record's timestamps (the document's start_up_s / end_up_s): CLOCK_MONOTONIC, as every `up_s` of olt_requests.json */
static u32 now_s(void)
{
	return omcid_oltreq_mono();
}

static void st_publish(void)
{
	omcid_oltreq_swdl(&g_st);
}

/*@ W1451 FWC: the newest download's outcome to the stream's readers (omcid_swstream.h): every byte they got is the image when the
 * outcome is stored / rejected and the CRC is the OLT's (the follower checks its own CRC against crc_olt) */
static void stream_end(u32 img, const char *outcome)
{
	if (!pretend() || (s32)img != (s32)g_st.instance)
		return;
	omcid_swstream_dl_end(outcome, g_st.received, g_st.declared, g_st.crc_known ? (s64)g_st.crc_olt : -1,
			      omcid_fwver_format_name(g_st.fw.format), g_st.have_version ? g_st.version : NULL,
			      g_st.have_version ? omcid_fwver_source_name(g_st.fw.source) : "unknown");
}

/* the capture: one file at a time (omcid_sys_swdl.c: OMCID_SWDL_CAPTURE_PART while it downloads, renamed to
 * OMCID_SWDL_CAPTURE_FILE when kept). why / code = the reason a capture stops being kept (NULL / WHY_NONE: it is kept). */
static void cap_stop(u32 img, bool keep, const char *why, u8 code)
{
	struct swim_dl *dl = &g_dl[img];
	char path[64];
	if (!dl->capturing)
		return;
	dl->capturing = false;
	if ((s32)img == g_cap_owner)
		g_cap_owner = -1;
	path[0] = 0;
	if (g_hooks.cap_end && g_hooks.cap_end(g_hooks.user, keep, path, sizeof path) != 0)
		keep = false, why = why ? why : "the capture file could not be closed", code = OMCID_SWDL_WHY_ERROR;
	g_cap_file = keep ? CAPF_FILE : CAPF_NONE;
	if ((s32)img == (s32)g_st.instance) {
		g_st.kept = keep;
		strlcpy(g_st.path, keep ? path : "", sizeof g_st.path);
		g_st.capture = keep ? OMCID_SWDL_CAP_KEPT : OMCID_SWDL_CAP_NOT_KEPT;
		g_st.capture_reason = keep ? OMCID_SWDL_WHY_NONE : code;
		if (!keep)
			strlcpy(g_st.not_kept, why ? why : "", sizeof g_st.not_kept);
	}
}

/*@ the memory rule's ADMISSION (omcid_swimage.h): MemAvailable >= the declared size + OMCID_SWDL_MEM_ADMIT_KB, in bytes — after
 * asking the logger for the shortfall when the first reading is short (W857: the reading that decides is the one AFTER).
 * *kb = the deciding reading (-1 unreadable); *gave = the kB the logger gave back (-1 not asked or no answer); *code = the
 * reason when refused */
static bool mem_admit(u32 size, char *why, u32 cap, long *kb, long *gave, u8 *code)
{
	u64 need = (u64)size + (u64)OMCID_SWDL_MEM_ADMIT_KB * 1024u;
	u32 need_kb = (u32)((need + 1023u) / 1024u);
	*gave = -1;
	*kb = g_hooks.mem_kb ? g_hooks.mem_kb(g_hooks.user) : -1;
	if (*kb < 0) {
		snprintf(why, cap, "MemAvailable unknown");
		*code = OMCID_SWDL_WHY_MEM_UNKNOWN;
		return false;
	}
	if ((u64)*kb * 1024u < need && g_hooks.mem_yield) {
		long g = g_hooks.mem_yield(g_hooks.user, need_kb - (u32)*kb);
		long again = g_hooks.mem_kb(g_hooks.user);
		*gave = g;
		if (again >= 0)
			*kb = again;
	}
	if ((u64)*kb * 1024u < need) {
		if (*gave >= 0)                               /* (the record's not_kept holds 63 characters) */
			snprintf(why, cap, "MemAvailable %ld kB < %u kB after the logger gave %ld kB", *kb, need_kb, *gave);
		else
			snprintf(why, cap, "MemAvailable %ld kB < %u kB (image + %u kB)", *kb, need_kb, OMCID_SWDL_MEM_ADMIT_KB);
		*code = OMCID_SWDL_WHY_ADMISSION;
		return false;
	}
	return true;
}

/* the memory rule's PRESSURE RELEASE (omcid_swimage.h): MemAvailable read kb < OMCID_SWDL_MEM_DROP_KB with a capture file
 * there — the FILE goes, the record stays (sizes, CRC, SHA-256 once complete), the download (if any) goes on uncaptured */
static void cap_drop_pressure(long kb)
{
	char why[96], line[300];
	bool mine = g_st.any && g_cap_gen == g_st.gen;
	u8 cap = OMCID_SWDL_CAP_DROPPED;
	const char *what;
	snprintf(why, sizeof why, "MemAvailable %ld kB < %u kB: dropped under memory pressure", kb, OMCID_SWDL_MEM_DROP_KB);
	if (g_cap_file == CAPF_PART && g_cap_owner >= 0) {
		what = "the capture being written (" OMCID_SWDL_CAPTURE_PART ") is deleted; the download goes on, not kept";
		cap_stop((u32)g_cap_owner, false, why, OMCID_SWDL_WHY_PRESSURE);
	} else {
		int r = g_hooks.cap_drop ? g_hooks.cap_drop(g_hooks.user) : -ENOSYS;
		if (r != 0 && r != -ENOENT) {
			omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] OLT software image capture: MemAvailable %ld kB < %u kB but "
					 OMCID_SWDL_CAPTURE_FILE " could not be removed (%d); tried again in %u s", kb,
					 OMCID_SWDL_MEM_DROP_KB, r, OMCID_SWDL_MEM_POLL_MS / 1000u);
			return;
		}
		if (r == -ENOENT) {
			cap = OMCID_SWDL_CAP_REMOVED;
			what = OMCID_SWDL_CAPTURE_FILE " was already gone (removed by hand)";
		} else {
			what = "the complete image (" OMCID_SWDL_CAPTURE_FILE ") is deleted";
		}
		if (mine) {
			g_st.kept = false;
			g_st.path[0] = 0;
			strlcpy(g_st.not_kept, cap == OMCID_SWDL_CAP_REMOVED ? "the file was removed" : why, sizeof g_st.not_kept);
		}
	}
	g_cap_file = CAPF_NONE;
	g_mem_next_ms = 0;
	if (mine) {
		g_st.capture = cap;
		g_st.capture_reason = cap == OMCID_SWDL_CAP_REMOVED ? OMCID_SWDL_WHY_NONE : OMCID_SWDL_WHY_PRESSURE;
		g_st.capture_mem_kb = (s32)kb;
		st_publish();
	}
	snprintf(line, sizeof line, "[omcid] OLT software image capture %s: MemAvailable %ld kB < %u kB — %s; the record (sizes, "
		    "CRC, SHA-256 once complete) is kept", cap == OMCID_SWDL_CAP_REMOVED ? "not dropped" : "DROPPED", kb,
		    OMCID_SWDL_MEM_DROP_KB, what);
	omcid_oltreq_log(OMCID_LOG_NOTICE, "%s", line);
}

void omcid_swimage_tick(u64 now_ms)
{
	long kb;
	{                                         /*@ W1451 FWC: the stream's readers / sink moved: the document says so */
		static u32 seen;
		struct omcid_swstream_status ss;
		omcid_swstream_status(&ss);
		if (ss.changes != seen) {
			seen = ss.changes;
			st_publish();
			omcid_oltreq_publish();
		}
	}
	if (g_cap_file == CAPF_NONE || !g_hooks.mem_kb) {
		g_mem_next_ms = 0;
		return;
	}
	if (!g_mem_next_ms) {                     /* the Start's admission was the last read: the next one a poll period (OMCID_SWDL_MEM_POLL_MS) from now */
		g_mem_next_ms = now_ms + OMCID_SWDL_MEM_POLL_MS;
		return;
	}
	if (now_ms < g_mem_next_ms)
		return;
	g_mem_next_ms = now_ms + OMCID_SWDL_MEM_POLL_MS;
	kb = g_hooks.mem_kb(g_hooks.user);
	if (kb < 0 || (u64)kb >= OMCID_SWDL_MEM_DROP_KB)
		return;
	cap_drop_pressure(kb);
}

/* take n image bytes at the running offset: bounded by the Start's size (as stock2's fread is, 0x440c14); REFUSE counts and
 * CRCs only; PRETEND also hashes, keeps the first 64 and the last 166 bytes, and appends to the capture */
static void take(u32 img, const u8 *p, u32 n)
{
	struct swim_dl *dl = &g_dl[img];
	u32 off = dl->bytes;
	if (off >= dl->size)
		return;
	if (n > dl->size - off)
		n = dl->size - off;
	if (!n)
		return;
	dl->crc = omcid_swimage_crc_update(dl->crc, p, n);
	if (pretend()) {
		sha256_update(&dl->sha, p, n);
		for (u32 i = 0; i < n; i++) {             /* the header and the trailer, wherever the window boundaries fall */
			u32 o = off + i;
			if (o < sizeof dl->head)
				dl->head[o] = p[i];
			if (dl->size >= SWIM_TAIL && o >= dl->size - SWIM_TAIL)
				dl->tail[o - (dl->size - SWIM_TAIL)] = p[i];
		}
		if (dl->capturing && (!g_hooks.cap_write || g_hooks.cap_write(g_hooks.user, p, n) != 0))
			cap_stop(img, false, "the capture file could not be written (tmpfs full?)", OMCID_SWDL_WHY_ERROR);
		if ((s32)img == g_fs_owner) {             /*@ OMCID-FIX(swdl stream version): kept or not, the window sees every byte */
			omcid_fwver_stream_feed(&g_fs, p, n);
			omcid_fwfmt_feed(&g_fx, p, n);        /*@ W1451 FWB: the container tail + the shape scan */
		}
		if ((s32)img == (s32)g_st.instance && g_st.state == SWIM_DOWNLOADING)
			omcid_swstream_dl_data(p, n);         /*@ W1451 FWC: to the stream's readers — a copy into the ring, never a wait */
	}
	dl->bytes += n;
	if ((s32)img == (s32)g_st.instance)
		g_st.received = dl->bytes;
}

/* the timer (stock2 0x41045c arm / 0x410544 stop; on expiry 0x4235f8 aborts and sets state 0). Ours is evaluated lazily
 * at every ME 7 action: the state is observable only through those actions' answers, so expiring it at the next action is
 * the same OLT-visible behaviour as a timer callback (INFERENCE). No clock hook = never armed. */
static void dl_arm(struct swim_dl *dl)
{
	u64 now;
	dl->armed = false;
	if (omcid_equip_uptime_us(&now)) {
		dl->deadline_us = now + (u64)OMCID_SWIMAGE_TIMEOUT_MS * 1000u;
		dl->armed = true;
	}
}

static void dl_expire(u32 img)
{
	struct swim_dl *dl = &g_dl[img];
	u64 now;
	if (dl->armed && omcid_equip_uptime_us(&now) && now >= dl->deadline_us) {
		dl->armed = false;
		dl->state = SWIM_IDLE;     /* 0x42363e: internal+16 = 0 (stock2's abort also writes /tmp/imageN.img — not ours) */
		if (pretend() && (s32)img == (s32)g_st.instance && g_st.state == SWIM_DOWNLOADING) {
			char line[200];
			cap_stop(img, false, "the download timed out (15 minutes without an End)", OMCID_SWDL_WHY_ENDED);
			g_st.state = SWIM_IDLE;
			g_st.outcome = OMCID_SWDL_OUT_TIMEOUT;
			g_st.t_end = now_s();
			g_st.w_end = omcid_oltreq_wall();
			stream_end(img, "timeout");
			st_publish();
			snprintf(line, sizeof line, "[omcid] OLT software download TIMEOUT: ME 7 instance %u, %u of %u bytes after "
				    "15 minutes without an End; dropped", img, dl->bytes, dl->size);
			omcid_oltreq_swdl_step(OMCI_ACT_SW_DL_END, (u16)img, "timeout", 0, OMCID_LOG_NOTICE, line);
		}
	}
}

static void dl_reset(void)
{
	for (u32 img = 0; img < 2; img++) {
		if (g_dl[img].state == SWIM_DOWNLOADING && pretend() && (s32)img == (s32)g_st.instance &&
		    g_st.state == SWIM_DOWNLOADING) {
			char line[160];
			cap_stop(img, false, "a MIB reset ended the download", OMCID_SWDL_WHY_ENDED);
			g_st.state = SWIM_IDLE;
			g_st.outcome = OMCID_SWDL_OUT_ABORTED;
			g_st.t_end = now_s();
			g_st.w_end = omcid_oltreq_wall();
			stream_end(img, "aborted");
			st_publish();
			snprintf(line, sizeof line, "[omcid] OLT software download ABORTED: ME 7 instance %u, %u of %u bytes — a MIB "
				    "reset ended it", img, g_dl[img].bytes, g_dl[img].size);
			omcid_oltreq_swdl_step(OMCI_ACT_SW_DL_END, (u16)img, "aborted", 0, OMCID_LOG_NOTICE, line);
		}
		cap_stop(img, false, "a MIB reset ended the download", OMCID_SWDL_WHY_ENDED);
	}
	memset(g_dl, 0, sizeof g_dl);
	g_fs_owner = -1;
	if (g_st.state == SWIM_STORED)
		g_st.state = SWIM_IDLE;
}

void omcid_swimage_config_reset(void)
{
	memset(&g_boot, 0, sizeof g_boot);
	omcid_swimage_hooks_set(NULL);
	memset(g_dl, 0, sizeof g_dl);
	memset(&g_st, 0, sizeof g_st);
	memset(&g_pr, 0, sizeof g_pr);
	memset(g_img, 0, sizeof g_img);
	g_olt = 0;
	g_cap_owner = -1;
	g_cap_file = CAPF_NONE;
	g_cap_gen = 0;
	g_mem_next_ms = 0;
	omcid_swstream_reset();
	g_fs_owner = -1;
	memset(g_owner_ver, 0, sizeof g_owner_ver);
	g_mode = OMCID_SWDL_PRETEND;
	g_tm = -1;
}

/* ================================================================================ helpers */
static u32 img_of(const struct me *me) { return me->instance & 1u; }   /* every stock2 call passes instance & 1 */

/*@ the attribute RAM effects (stock2 Start @0x4238e0-0x4238ec; store callback 0x423670 failure arm @0x4236ea-0x4236f6):
 * is_valid = 0 and the 14 version bytes zeroed — in the ME's RAM only; the U-Boot env is untouched here */
static void ram_invalidate(struct me *me)
{
	me->data[OMCID_SWIMAGE_OFF_VALID] = 0;
	memset(me->data + OMCID_SWIMAGE_OFF_VERSION, 0, OMCID_SWIMAGE_VERSION_LEN);
	g_olt &= ~(1u << img_of(me));
}

static bool ram_committed_or_active(const struct me *me)
{
	return me->data[OMCID_SWIMAGE_OFF_COMMITTED] == 1 || me->data[OMCID_SWIMAGE_OFF_ACTIVE] == 1;
}

/*@ a fixed-length response: the extended content length stock2 sets (Start 3 @0x4237d8, Section 2 @0x42376a, End 2
 * @0x42345c, Activate 1 @0x4232ce, Commit 1 @0x42316e); in a baseline frame the trailing zero bytes are the codec's own
 * padding, so the same bytes are exact for both formats */
static void put_rsp(struct omci_rsp *rsp, u8 result, u8 b1, u32 len)
{
	omci_rsp_put_u8(rsp, result);
	if (len > 1)
		omci_rsp_put_u8(rsp, b1);
	for (u32 i = 2; i < len; i++)
		omci_rsp_put_u8(rsp, 0);
}

static u32 be32_in(const struct omci_msg *req, u32 off)
{
	u32 v = 0;
	for (u32 i = 0; i < 4; i++)
		v = v << 8 | (off + i < req->content_len ? req->content[off + i] : 0u);
	return v;
}


/* the driver's download test mode, set only when it is not already what this download needs */
static bool test_mode(bool on)
{
	if (g_tm == (on ? 1 : 0))
		return true;
	if (!g_hooks.test_mode || g_hooks.test_mode(g_hooks.user, on) != 0) {
		g_tm = -1;
		return false;
	}
	g_tm = on ? 1 : 0;
	return true;
}

/* ================================================================================ ME 7 init (stock2 0x422f68) */
static void swimage_init(struct mib *mib, struct me *me)
{
	u32 img = img_of(me);
	(void)mib;
	/* stock2 fails the init of an instance whose high byte is non-zero (0x422fca -> -1, the ME is not created); our
	 * me_init_fn cannot fail. Such an instance is never made: the template creates `7 0` / `7 1` and ME 7 has no Create.
	 * Ours leaves its data zeroed. */
	if (me->instance >> 8)
		return;
	(void)omcid_swimage_boot_read();
	memcpy(me->data + OMCID_SWIMAGE_OFF_VERSION, g_boot.version[img], OMCID_SWIMAGE_VERSION_LEN);
	me->data[OMCID_SWIMAGE_OFF_COMMITTED] = g_boot.committed[img];
	me->data[OMCID_SWIMAGE_OFF_ACTIVE] = g_boot.active[img];
	me->data[OMCID_SWIMAGE_OFF_VALID] = g_boot.valid[img];
	/* the OEM's attributes 5 / 6 (product code, image hash) where the class in force has them (a
	 * derived ME 7: the OEM's class appended to stock2's) — STORED cells, the model's (7.I.5 / 7.I.6), never the pretence's or
	 * the boot's; a cell the model does not state stays zero */ /*@ W1342 (W1334 step 2, W1333 R1) */
	{
		struct omcid_persona_swcell scv;
		const struct omcid_persona_swcell *sc = omcid_persona_swcells(img, &scv) ? &scv : NULL;
		for (u8 i = 0; sc && me->cls && i < me->cls->nattr; i++) {
			const struct me_attr *at = &me->cls->attrs[i];
			if (at->number == 5 && sc->has_pc && at->size == sizeof sc->product_code)
				memcpy(me->data + at->offset, sc->product_code, sizeof sc->product_code);   /* persona-mutant:swcell_pc */
			if (at->number == 6 && sc->has_hash && at->size == sizeof sc->image_hash)
				memcpy(me->data + at->offset, sc->image_hash, sizeof sc->image_hash);
		}
	}
	/*@ a fresh instance has a fresh internal block (stock2 malloc + memset 24 @0x422f92-0x422fbc): idle */
	cap_stop(img, false, "the ME was re-created (MIB reset)", OMCID_SWDL_WHY_ENDED);
	memset(&g_dl[img], 0, sizeof g_dl[img]);
	/* the pretence's OLT versions are in the boot values; anything else the RAM held is gone */
	if (g_pr.valid && (g_pr.over & (1u << img)))
		g_olt |= 1u << img;
	else
		g_olt &= ~(1u << img);
}

/*@ the template path (the template's "7 0" / "7 1" lines, mib_me_create_ex): stock2's init 0x422f68 builds its image on
 * its own stack from the boot values (zeroed @0x422f82-0x422f8e, filled per attribute) — the template image is NOT used —
 * then me_data_write; an instance with a high byte fails (-1 @0x422fca). (framework, 2026-10-14: the template path ran
 * only the default init, so a template-made ME 7 answered zeros — omcid_exec_diff phase 2, the r604 Get of ME 7 0/1.) */
static enum omci_result swimage_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	(void)init_data;
	if (me->instance >> 8)
		return OMCI_MR_PROC_ERR;
	return mib_me_init_patched(ctx, mib, me, NULL, swimage_init);
}

/* ================================================================================ Start Software Download (19)
 * stock2 start_dl_action_handle 0x4237a0. Request: content[0] window size - 1, content[1..4] image size (BE). */
static void start_pretend(struct me *me, struct swim_dl *dl, u8 window, bool extended, const u8 pv[2][OMCID_SWIMAGE_VERSION_LEN])
{
	u32 img = img_of(me);
	char why[96], line[320], lg[64];
	bool keep;
	u32 gen = g_st.gen + 1u;
	long kb = -1, gave = -1;
	u8 code = OMCID_SWDL_WHY_NONE;
	why[0] = 0;
	/* where the bytes come from (the head of this file): the driver's window for a baseline download when the test mode is
	 * (or can be set) on; else every section's message */
	dl->extended = extended;
	if (!extended && test_mode(true))
		dl->src = OMCID_SWDL_SRC_DRIVER;
	else {
		if (extended)
			(void)test_mode(false);       /* the driver's accumulator assumes the baseline layout */ /*@ W425 §1.1 */
		dl->src = OMCID_SWDL_SRC_MESSAGE;
	}
	sha256_init(&dl->sha);
	memset(dl->head, 0, sizeof dl->head);
	memset(dl->tail, 0, sizeof dl->tail);
	omcid_fwver_stream_init(&g_fs, dl->size);   /*@ OMCID-FIX(swdl stream version): whatever the memory rule decides below */
	omcid_fwfmt_init(&g_fx, dl->size, pv[0], pv[1], true);   /*@ W1451 FWB: the shape of what both instances present now */
	g_fs_owner = (s32)img;
	/* ONE kept image at a time: this download replaces the capture (whoever held it) */
	if (g_cap_owner >= 0)
		cap_stop((u32)g_cap_owner, false, "a new download replaced it", OMCID_SWDL_WHY_ENDED);
	keep = false;
	if (!dl->size) {
		strlcpy(why, "the image is empty", sizeof why);
		code = OMCID_SWDL_WHY_EMPTY;
	} else if (!g_hooks.cap_begin || !g_hooks.cap_write || !g_hooks.cap_end) {
		strlcpy(why, "no capture in this build", sizeof why);
		code = OMCID_SWDL_WHY_ERROR;
	} else if (mem_admit(dl->size, why, sizeof why, &kb, &gave, &code)) {   /* the memory rule's ADMISSION (omcid_swimage.h) */
		int r = g_hooks.cap_begin(g_hooks.user, dl->size);
		if (r == 0)
			keep = true;
		else {
			snprintf(why, sizeof why, "the capture file could not be created (%d)", r);
			code = OMCID_SWDL_WHY_ERROR;
		}
	}
	dl->capturing = keep;
	if (keep) {
		g_cap_owner = (s32)img;
		g_cap_file = CAPF_PART;               /* cap_begin replaced any complete file of an earlier download */
		g_cap_gen = gen;
		g_mem_next_ms = 0;                    /* the pressure release's first read: a poll period after the tick next sees it */
	}
	/* the record */
	memset(&g_st, 0, sizeof g_st);
	g_st.gen = gen;
	g_st.capture = keep ? OMCID_SWDL_CAP_WRITING : OMCID_SWDL_CAP_NOT_KEPT;
	g_st.capture_reason = keep ? OMCID_SWDL_WHY_NONE : code;
	g_st.capture_mem_kb = kb >= 0 ? (s32)kb : -1;
	g_st.any = true;
	g_st.mode = (u8)g_mode;
	g_st.state = SWIM_DOWNLOADING;
	g_st.instance = (u8)img;
	g_st.window = window;
	g_st.extended = extended;
	g_st.source = dl->src;
	g_st.declared = dl->size;
	g_st.kept = keep;
	strlcpy(g_st.not_kept, keep ? "" : why, sizeof g_st.not_kept);
	strlcpy(g_st.path, keep ? OMCID_SWDL_CAPTURE_PART : "", sizeof g_st.path);
	g_st.t_start = now_s();
	g_st.w_start = omcid_oltreq_wall();
	omcid_swstream_dl_start((u8)img, extended, dl->size);   /*@ W1451 FWC: the readers attached now follow it */
	st_publish();
	lg[0] = 0;
	if (keep && gave > 0)                     /* the memory came from the logger's history */ /*@ W857 */
		snprintf(lg, sizeof lg, " (the logger gave back %ld kB first)", gave);
	snprintf(line, sizeof line, "[omcid] OLT software download START: ME 7 instance %u, %u bytes declared, window %u "
		    "sections, %s frames, bytes from the %s; %s%s%s", img, dl->size, (u32)window + 1u,
		    extended ? "extended" : "baseline", dl->src == OMCID_SWDL_SRC_DRIVER ? "driver's window" : "messages",
		    keep ? "kept in RAM, " OMCID_SWDL_CAPTURE_FILE " when complete — never installed" : "NOT kept: ",
		    keep ? "" : why, lg);
	omcid_oltreq_swdl_step(OMCI_ACT_SW_DL_START, me->instance, "start", 0, OMCID_LOG_NOTICE, line);
}

static enum omci_result swim_start(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	u32 img = img_of(me);
	struct swim_dl *dl = &g_dl[img];
	u8 window;
	u32 size;
	(void)ctx;
	dl_expire(img);
	if (req->extended && req->content_len < 3) {          /* 0x4237e4: content length < 3 -> 1, nothing else done */
		put_rsp(rsp, OMCI_MR_PROC_ERR, 0, 3);
		return OMCI_MR_PROC_ERR;
	}
	dl->armed = false;                                    /* 0x4237fa: the timer is stopped first */
	/* 0x423802-0x42380e: a download already in progress is aborted — stock2's abort 0x440e84 writes the buffer to
	 * /tmp/imageN.img and frees it; ours (PRETEND) drops its capture. The state is NOT reset there (DATA). */
	if (pretend() && dl->state == SWIM_DOWNLOADING && (s32)img == (s32)g_st.instance && g_st.state == SWIM_DOWNLOADING) {
		cap_stop(img, false, "the OLT started the download again", OMCID_SWDL_WHY_ENDED);
		g_st.outcome = OMCID_SWDL_OUT_ABORTED;
		g_st.state = SWIM_IDLE;
		g_st.t_end = now_s();
		stream_end(img, "aborted");
		st_publish();
	}
	if (ram_committed_or_active(me)) {                    /* 0x423816 / 0x42381c -> 3 */
		put_rsp(rsp, OMCI_MR_PARAM_ERR, 0, 3);
		omcid_oltreq_swdl_step(OMCI_ACT_SW_DL_START, me->instance, "start", OMCI_MR_PARAM_ERR, OMCID_LOG_NOTICE,
				       pretend() ? "[omcid] OLT software download START refused: the target image is the "
				       "active or committed one (stock2's answer 3)" : NULL);
		return OMCI_MR_PARAM_ERR;
	}
	/* 0x423834-0x42387e: baseline echoes the OLT's window (content[0]); an extended Start answers 4 whatever was asked */
	window = req->extended ? 4u : (req->content_len ? req->content[0] : 0u);
	size = be32_in(req, 1);
	/*@ ⛔ OMCID-FIX(swdl any size) (W1451 FWB, 2026-12-05): no size refusal — the original ONT takes whatever its operator pushes
	 * (stock2 answers 1 only when its malloc of the whole image fails, 0x440eb4: a limit of ITS unit, not of the model). The RAM
	 * copy is a separate decision (the memory rule, start_pretend); the answers never depend on it. Until W1451 a Start over
	 * 16 MiB was answered 1 here (a 46 MB HWNP push could never be taken). */
	dl->window = window;
	dl->size = size;
	dl->bytes = 0;                                        /* 0x423886 internal+20 = 0 */
	dl->crc = 0xFFFFFFFFu;                                /* 0x423888 internal+8 = -1 */
	if (me->instance >> 8) {                              /* 0x4238aa: -1, abort -> 1 (unreachable: see swimage_init) */
		put_rsp(rsp, OMCI_MR_PROC_ERR, window, 3);
		return OMCI_MR_PROC_ERR;
	}
	/*@ ⛔ OMCID-FIX(swdl no image buffer) + OMCID-FIX(swdl no env write)
	 * NOT DONE (both modes; DEVIATIONS §G "OLT firmware guard", #485): stock2's 0x440ea4 mallocs the whole image (0x440eb4)
	 * and starts a thread (0x440af8 -> 0x440ab0) that runs `fw_setenv imageN_is_valid 0` — invalidating the U-Boot
	 * fallback slot before a byte has arrived. Ours: no env write, ever; REFUSE holds no image at all, PRETEND streams the
	 * bytes to a RAM file (start_pretend), never a malloc of the OLT's size. */
	/*@ W1451 FWB: the versions both instances PRESENT now (the shape scan's input) and what this one held (an image stored without
	 * a version keeps it), taken before the invalidation below */
	u8 pv[2][OMCID_SWIMAGE_VERSION_LEN];
	for (u32 i = 0; i < 2; i++) {
		const struct me *m = mib_me_find(mib, OMCID_SWIMAGE_CLASS, (u16)i);
		u8 d[OMCID_SWIMAGE_DATA_SIZE];
		memset(pv[i], 0, sizeof pv[i]);
		if (!m)
			continue;
		memcpy(d, m->data, sizeof d);
		swimage_present(m, d);
		memcpy(pv[i], d + OMCID_SWIMAGE_OFF_VERSION, OMCID_SWIMAGE_VERSION_LEN);
	}
	memcpy(dl->prev_ver, me->data + OMCID_SWIMAGE_OFF_VERSION, OMCID_SWIMAGE_VERSION_LEN);
	dl->prev_olt = (g_olt & (1u << img)) != 0;
	ram_invalidate(me);                                   /* 0x4238e0-0x4238ec: RAM is_valid 0, version zeroed */
	mib_data_sync_bump(mib);                              /* 0x4238ee -> 0x40c3c8 (ONU-Data(2) attr 1 ++) */
	dl_arm(dl);                                           /* 0x423924: 900000 ms */
	dl->state = SWIM_DOWNLOADING;                         /* 0x423958 internal+16 = 1 */
	if (pretend())
		start_pretend(me, dl, window, req->extended, (const u8 (*)[OMCID_SWIMAGE_VERSION_LEN])pv);
	put_rsp(rsp, OMCI_MR_OK, window, 3);                  /* 0x42395a content[0] = 0 */
	return OMCI_MR_OK;
}

/* ================================================================================ Download Section (20)
 * stock2 dl_section_action_handle 0x42372c. content[0] = section number, then the image bytes (31 in a baseline frame). */

/*@ PRETEND, source DRIVER, the window's AR = 1 section: stock2's window read 0x440bf8 — nothing left to read (offset >= size)
 * -> 0 (0x440c0a); else read the proc file: an open failure -> 1, ZERO bytes -> 1 (0x440c3e: the driver published an empty
 * window — a lost or out-of-order section, W425 §5.1 — the OLT re-sends the window), else the bytes are appended (bounded
 * by the size) and CRC'd -> 0.
 * ⛔ OMCID-FIX(swdl capture) — one check stock2 lacks: the window's last 31 bytes must be THIS section's bytes (the driver
 * appends the AR = 1 section last, W425 §1.1 / §5.1); a window that is not this one (a stale buffer: the driver had no
 * test mode) is answered 1 instead of being appended, so the OLT re-sends the window rather than the whole image failing
 * its CRC at End. */
static u8 window_take(u32 img, struct swim_dl *dl, const struct omci_msg *req)
{
	static u8 win[OMCID_SWDL_WINDOW_MAX + 16u];
	long n;
	g_st.windows++;
	if (dl->bytes >= dl->size)
		return OMCI_MR_OK;
	n = g_hooks.dl_window ? g_hooks.dl_window(g_hooks.user, win, sizeof win) : -1;
	if (n <= 0 || n > (long)OMCID_SWDL_WINDOW_MAX || req->content_len < 1u + OMCID_SWDL_SECTION ||
	    (u32)n < OMCID_SWDL_SECTION ||
	    memcmp(win + (u32)n - OMCID_SWDL_SECTION, req->content + 1, OMCID_SWDL_SECTION) != 0) {
		g_st.bad_windows++;
		omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] OLT software download: ME 7 instance %u, window %u refused (%s; %ld "
				 "bytes read): answered 1, the OLT re-sends it", img, g_st.windows,
				 n < 0 ? "the driver's window could not be read" : n == 0 ? "the driver published no bytes" :
				 n > (long)OMCID_SWDL_WINDOW_MAX ? "more than the driver's buffer" :
				 "its last section is not this one", n);
		return OMCI_MR_PROC_ERR;
	}
	take(img, win, (u32)n);
	return OMCI_MR_OK;
}

static enum omci_result swim_section(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				     const struct omci_msg *req, struct omci_rsp *rsp)
{
	u32 img = img_of(me);
	struct swim_dl *dl = &g_dl[img];
	u8 section = req->content_len ? req->content[0] : 0u;
	u8 result = OMCI_MR_OK;
	(void)ctx; (void)mib;
	dl_expire(img);
	if (!pretend()) {
		/*@ REFUSE (#375, unchanged): every section reaches us (no test mode) and only its byte count and CRC are kept,
		 * bounded by the size the Start announced (as stock2's fread is). INFERENCE: the bytes counted are the bytes
		 * stock2's driver would hand over, in arrival order; a re-sent window would be counted twice. */
		if (dl->state == SWIM_DOWNLOADING && req->content_len > 1 && dl->bytes < dl->size)
			take(img, req->content + 1, req->content_len - 1u);
		if (!req->ar)                                 /* 0x42374e: AR clear -> return before any response byte */
			return OMCI_RESULT_NO_REPLY;
		/* 0x423756-0x42378e: [result, section number]; ours has no read to fail: 0 */
		put_rsp(rsp, OMCI_MR_OK, section, 2);
		return OMCI_MR_OK;
	}
	if (dl->state == SWIM_DOWNLOADING) {
		if (!req->ar) {
			/* an AR = 0 section reached omcid: the driver is not keeping them (no test mode, or an extended download) —
			 * take it from the message; a DRIVER download switches to MESSAGE for the rest (its earlier windows came
			 * through the driver, in order: nothing is taken twice) */
			if (dl->src == OMCID_SWDL_SRC_DRIVER) {
				dl->src = OMCID_SWDL_SRC_MESSAGE;
				g_st.source = dl->src;
				if (!dl->said_ar0)
					omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] OLT software download: AR=0 sections reach omcid (the "
							 "driver's download test mode is off): taking them from the messages");
				dl->said_ar0 = true;
			}
			if (req->content_len > 1)
				take(img, req->content + 1, req->content_len - 1u);
			return OMCI_RESULT_NO_REPLY;
		}
		/* the command pipe's `swiu` (omcid_cli.c) carries its whole window IN the request (content_len up to 2049, which no
		 * OLT frame has: a parsed baseline frame has 32): its bytes are the message's, whatever the source */
		if (dl->src == OMCID_SWDL_SRC_DRIVER && (req->extended || req->content_len <= 32u)) {
			result = window_take(img, dl, req);
		} else {
			g_st.windows++;
			if (req->content_len > 1)
				take(img, req->content + 1, req->content_len - 1u);
		}
		/* (the memory rule's pressure release is omcid_swimage_tick's, on omcid's loop — not a per-window read) */
		st_publish();
	} else if (!req->ar) {
		return OMCI_RESULT_NO_REPLY;
	}
	put_rsp(rsp, result, section, 2);
	return (enum omci_result)result;
}

/* ================================================================================ End Software Download (21)
 * stock2 end_dl_action_handle 0x4233d8. Request: content[0..3] CRC-32 (BE), content[4..7] image size (BE). */

/* PRETEND: stock2's store, done at once (0x4411cc -> 0x441678 -> 0x440cc0): the image must start with the uImage magic
 * 0x27051956 (0x440d88) and carry arch 5 = MIPS at byte 29 (0x440dc2); then its version is the 14 bytes at size - 142
 * (0x440e04) and a 24-byte field sits at size - 166 (0x440e1e). Ours also refuses an image too short to hold those
 * (stock2 reads outside its buffer then). Returns true when the image passes. This is the End's version READER 1 and it is
 * stock2's rule unchanged; when it fails, end_pretend_ok tries reader 2 (a cramfs, omcid_fwver.h) before refusing. */
static bool store_check(struct swim_dl *dl, char *why, u32 cap)
{
	if (dl->size < SWIM_TAIL) {
		snprintf(why, cap, "%u bytes: too short for a uImage with a version trailer", dl->size);
		return false;
	}
	if (get_be32(dl->head) != 0x27051956u) {
		snprintf(why, cap, "not a uImage (magic 0x%08x)", get_be32(dl->head));
		return false;
	}
	if (dl->head[29] != 5u) {
		snprintf(why, cap, "not a MIPS image (uImage arch %u)", dl->head[29]);
		return false;
	}
	return true;
}

/* reader 2's bytes when the stream could not read them (below): the kept capture file, read-only through the daemon's hook
 * (omcid_sys_swdl.c hk_cap_read) */
static long cap_rd(void *user, u32 off, u8 *buf, u32 n)
{
	(void)user;
	return g_hooks.cap_read(g_hooks.user, off, buf, n);
}

/* a cramfs superblock magic at offset 0, either byte order (what the first 64 bytes can say without the capture) */
static bool head_cramfs(const struct swim_dl *dl)
{
	u32 m = get_be32(dl->head);
	return dl->size >= 4u && (m == 0x28cd3d45u || m == 0x453dcd28u);
}

/* the version's text for a log line: "…" escaped, or "unknown" */
static void ver_words(const struct omcid_fwver *fw, bool known, char *out, u32 cap)
{
	char v[OMCID_OLTREQ_TEXT];
	if (!known) {
		snprintf(out, cap, "version unknown (%s)", fw->why ? omcid_fwver_why_text(fw->why) : "no reader found one");
		return;
	}
	(void)omcid_oltreq_escape(fw->version, OMCID_SWIMAGE_VERSION_LEN, v, sizeof v);
	snprintf(out, cap, "version \"%s\" (%s%s)", v, omcid_fwver_source_name(fw->source), fw->derived ? ", derived" : "");
}

static enum omci_result end_pretend_ok(struct mib *mib, struct me *me, struct swim_dl *dl, struct omci_rsp *rsp)
{
	u32 img = img_of(me);
	char why[96], line[360], vw[160], sha[17], fmtw[40];
	bool pass = store_check(dl, why, sizeof why), mine = dl->capturing, from_copy = false;
	bool streamed = (s32)img == g_fs_owner;
	struct omcid_fwver *fw = &g_st.fw;
	(void)mib;
	g_st.have_hdr = dl->size >= sizeof dl->head;
	memcpy(g_st.hdr, dl->head, sizeof g_st.hdr);
	g_st.have_tail = dl->size >= SWIM_TAIL;
	memcpy(g_st.tail24, dl->tail, 24);
	sha256_final(&dl->sha, g_st.sha256);
	g_st.have_sha = true;
	g_st.t_end = now_s();
	g_st.w_end = omcid_oltreq_wall();
	/* the bytes are kept whatever the image turns out to be (CRC and size are right): the capture is closed FIRST, so reader 2
	 * below reads the complete file (stock2 unlinks its /tmp file on a failed store, 0x440e44 — ours keeps it for the user) */
	cap_stop(img, true, NULL, OMCID_SWDL_WHY_NONE);
	memset(fw, 0, sizeof *fw);
	/*@ ⛔ OMCID-FIX(swdl stored whatever the format) — its bound (omcid_swimage.h OMCID_SWDL_IMAGE_MIN, W1451 FWC): an image shorter
	 * than the shortest header a reader needs is NOT stored — the failure arm exactly as before W1451 (stock2's callback 0x423670
	 * failure arm @0x4236ea: is_valid 0, version zeroed, state 0; End 6 now, the re-sent End 1), whatever the owner's key says; the
	 * bytes stay kept for the user as that arm kept them. MEO's 2-byte push to instance 1 answered so on r682 and was not retried. */
	if (dl->size < OMCID_SWDL_IMAGE_MIN) {
		fw->format = OMCID_FWVER_FMT_UNKNOWN;
		fw->why = OMCID_FWVER_WHY_TOO_SHORT;
		g_st.have_version = false;
		memset(g_st.version, 0, sizeof g_st.version);
		for (u32 i = 0; i < 8; i++)
			snprintf(sha + 2 * i, 3, "%02x", g_st.sha256[i]);
		ram_invalidate(me);
		dl->state = SWIM_IDLE;
		g_st.state = SWIM_IDLE;
		g_st.outcome = OMCID_SWDL_OUT_REJECTED;
		stream_end(img, "rejected");
		snprintf(line, sizeof line, "[omcid] OLT software download END: ME 7 instance %u, %u bytes, CRC %08x ok, but %u bytes: %s: not "
			    "stored, ME 7 reports it invalid as the vendor's store would; sha256 %s…; %s", img, dl->size, g_st.crc_ours, dl->size,
			    omcid_fwver_why_text(OMCID_FWVER_WHY_TOO_SHORT), sha,
			    g_st.kept ? "kept in RAM: " OMCID_SWDL_CAPTURE_FILE : "not kept");
		st_publish();
		omcid_oltreq_swdl_step(OMCI_ACT_SW_DL_END, me->instance, "rejected", OMCI_MR_DEVICE_BUSY, OMCID_LOG_NOTICE, line);
		/* stock2 answers 6 while its store thread runs; the re-sent End finds state 0 and answers 1 (0x4234c4) */
		put_rsp(rsp, OMCI_MR_DEVICE_BUSY, 0, 2);
		return OMCI_MR_DEVICE_BUSY;
	}
	if (pass) {
		/* reader 1, stock2's: the version is the uImage trailer's 14 bytes (0x440e04) */
		fw->format = OMCID_FWVER_FMT_UIMAGE;
		fw->source = OMCID_FWVER_SRC_UIMAGE_TRAILER;
		memcpy(fw->version, dl->tail + 24, OMCID_SWIMAGE_VERSION_LEN);
	} else {
		/*@ ⛔ OMCID-FIX(swdl cramfs version) + OMCID-FIX(swdl stream version) (W850): reader 2, a cramfs's /etc/sys.cfg SWVER,
		 * read ON THE STREAM; the kept copy only when the stream could not decide for a reason the whole file overcomes */
		bool readable = mine && g_cap_file == CAPF_FILE && g_hooks.cap_read;
		pass = streamed && omcid_fwver_stream_result(&g_fs, fw);
		if (!pass && readable && (!streamed || fw->why == OMCID_FWVER_WHY_PASSED || fw->why == OMCID_FWVER_WHY_LIMIT)) {
			pass = omcid_fwver_cramfs(cap_rd, NULL, dl->size, fw);
			from_copy = true;
		} else if (!pass && !streamed) {
			(void)omcid_fwver_cramfs(NULL, NULL, dl->size, fw);      /* neither: why not_kept */
		}
		if (!streamed && !readable && head_cramfs(dl))
			fw->format = OMCID_FWVER_FMT_CRAMFS;
		/*@ ⛔ OMCID-FIX(swdl container version) (W1451 FWB): the container table (omcid_fwfmt.h), then the shape scan — both on the
		 * stream, in bounded memory, whatever the image's size */
		if (!pass && streamed && fw->format != OMCID_FWVER_FMT_CRAMFS) {
			u32 hn;
			const u8 *h = omcid_fwver_stream_head(&g_fs, &hn);
			struct omcid_fwver t;
			bool ran;
			memset(&t, 0, sizeof t);
			if (omcid_fwfmt_table(h, hn, &g_fx, &t)) {
				*fw = t;
				pass = true;
			} else if (t.format) {
				*fw = t;                                  /* a known container without a readable version */
			}
			if (!pass) {
				t = *fw;
				if (omcid_fwfmt_shape(&g_fx, &t, &ran)) {
					*fw = t;
					pass = true;
				} else if (ran && t.why == OMCID_FWVER_WHY_AMBIGUOUS) {
					fw->why = t.why;
				}
			}
		}
	}
	/* the owner's value wins over a read one (gpon.onu.olt_fw_version) */
	if (g_owner_ver[0]) {
		memcpy(fw->version, g_owner_ver, OMCID_SWIMAGE_VERSION_LEN);
		fw->source = OMCID_FWVER_SRC_OWNER;
		fw->derived = false;
		fw->why = OMCID_FWVER_WHY_NONE;
		pass = true;
	}
	if (!fw->format)
		fw->format = OMCID_FWVER_FMT_UNKNOWN;
	g_st.have_version = pass;
	memcpy(g_st.version, fw->version, OMCID_SWIMAGE_VERSION_LEN);
	for (u32 i = 0; i < 8; i++)
		snprintf(sha + 2 * i, 3, "%02x", g_st.sha256[i]);
	/*@ ⛔ OMCID-FIX(swdl stored whatever the format) (W1451 FWB, 2026-12-05): the CRC and the size decide, as on the original ONT —
	 * an image whose CRC and size match is STORED and valid (End 6, the re-sent End 0: stock2's state-3 arm) whether or not a
	 * version could be read. stock2's store refused every image that is not a MIPS uImage (0x440d88 / 0x440dc2 -> the callback's
	 * failure arm, End 6 then 1): a limit of ITS store, which an operator pushing its own ONT's firmware never meets on the
	 * original. With a version: it goes into ME 7 (stock2 0x4236e0). Without one: the instance keeps the version text it had
	 * before the Start (the owner can state the right one: gpon.onu.olt_fw_version). Ours writes NO flash slot and NO env —
	 * stock2's mtd write / fw_setenv 0x4412a4 / 0x440ab0 are deliberately not implemented (OMCID-FIX(swdl no env write)). */
	me->data[OMCID_SWIMAGE_OFF_VALID] = 1;
	if (pass) {
		memcpy(me->data + OMCID_SWIMAGE_OFF_VERSION, g_st.version, OMCID_SWIMAGE_VERSION_LEN);
		g_olt |= 1u << img;
	} else {
		memcpy(me->data + OMCID_SWIMAGE_OFF_VERSION, dl->prev_ver, OMCID_SWIMAGE_VERSION_LEN);
		if (dl->prev_olt)
			g_olt |= 1u << img;
	}
	memcpy(g_img[img].sha, g_st.sha256, 32);
	g_img[img].size = dl->size;
	dl->state = SWIM_STORED;
	g_st.state = SWIM_STORED;
	g_st.outcome = OMCID_SWDL_OUT_OK;
	stream_end(img, "stored");
	ver_words(fw, pass, vw, sizeof vw);
	if (fw->format == OMCID_FWVER_FMT_UIMAGE) {
		char nm[OMCID_OLTREQ_TEXT];
		(void)omcid_oltreq_escape(dl->head + 32, 32, nm, sizeof nm);   /* the uImage name: 32 bytes at 32 */
		snprintf(line, sizeof line, "[omcid] OLT software download END: ME 7 instance %u, %u bytes, CRC %08x ok, uImage \"%s\" "
			    "arch %u, %s, sha256 %s…; stored; %s — never installed", img, dl->size, g_st.crc_ours, nm, dl->head[29], vw, sha,
			    g_st.kept ? "kept in RAM: " OMCID_SWDL_CAPTURE_FILE : "not kept");
	} else {
		if (fw->format == OMCID_FWVER_FMT_CRAMFS)
			snprintf(fmtw, sizeof fmtw, "cramfs (%s-endian at %u)", fw->big_endian ? "big" : "little", fw->offset);
		else if (fw->format == OMCID_FWVER_FMT_UNKNOWN)
			snprintf(fmtw, sizeof fmtw, "format unknown (first bytes %02x%02x%02x%02x)", dl->head[0], dl->head[1], dl->head[2],
				 dl->head[3]);
		else
			snprintf(fmtw, sizeof fmtw, "%s", omcid_fwver_format_name(fw->format));
		snprintf(line, sizeof line, "[omcid] OLT software download END: ME 7 instance %u, %u bytes, CRC %08x ok, %s, %s%s, sha256 "
			    "%s…; stored; %s — never installed", img, dl->size, g_st.crc_ours, fmtw, vw,
			    from_copy ? ", read from the kept copy" : streamed ? ", read as it arrived" : "", sha, g_st.kept ? "kept in RAM: " OMCID_SWDL_CAPTURE_FILE : "not kept");
	}
	st_publish();
	omcid_oltreq_swdl_step(OMCI_ACT_SW_DL_END, me->instance, "end", OMCI_MR_DEVICE_BUSY, OMCID_LOG_NOTICE, line);
	/* stock2 answers 6 while its store thread runs (0x4235c4); the OLT re-sends End: 0 once stored (state 3, 0x4234c8) */
	put_rsp(rsp, OMCI_MR_DEVICE_BUSY, 0, 2);
	return OMCI_MR_DEVICE_BUSY;
}

/*@ W1451 FWB: gpon.onu.olt_fw_version, the owner's version (omcid_swimage.h) */
void omcid_swimage_owner_version(struct mib *mib, const u8 *v, u32 n)
{
	u8 nv[OMCID_SWIMAGE_VERSION_LEN];
	u32 img;
	struct me *m;
	char line[200], t[OMCID_OLTREQ_TEXT];
	memset(nv, 0, sizeof nv);
	if (v)
		memcpy(nv, v, n < sizeof nv ? n : sizeof nv);
	if (!memcmp(nv, g_owner_ver, sizeof nv))
		return;
	memcpy(g_owner_ver, nv, sizeof nv);
	if (!nv[0] || !pretend() || !g_st.any || g_st.outcome != OMCID_SWDL_OUT_OK || !mib)
		return;
	img = g_st.instance & 1u;
	m = mib_me_find(mib, OMCID_SWIMAGE_CLASS, (u16)img);
	if (!m || !m->data[OMCID_SWIMAGE_OFF_VALID])
		return;
	memcpy(m->data + OMCID_SWIMAGE_OFF_VERSION, nv, sizeof nv);
	g_olt |= 1u << img;
	memcpy(g_st.version, nv, sizeof nv);
	memcpy(g_st.fw.version, nv, sizeof nv);
	g_st.fw.source = OMCID_FWVER_SRC_OWNER;
	g_st.fw.derived = false;
	g_st.fw.why = OMCID_FWVER_WHY_NONE;
	g_st.have_version = true;
	if (g_pr.valid) {                     /* an Activate / Commit since: the pretence carries the owner's version from now on */
		g_pr.over |= (u8)(1u << img);
		memcpy(g_pr.ver[img], nv, sizeof nv);
		memcpy(g_pr.sha256[img], g_img[img].sha, 32);
		g_pr.size[img] = g_img[img].size;
		omcid_oltreq_pretend(&g_pr);
		if (g_hooks.pretend_save)
			(void)g_hooks.pretend_save(g_hooks.user, &g_pr);
	}
	st_publish();
	(void)omcid_oltreq_escape(nv, OMCID_SWIMAGE_VERSION_LEN, t, sizeof t);
	snprintf(line, sizeof line, "[omcid] OLT software image %u: ME 7 now reports the owner's version \"%s\" (gpon.onu.olt_fw_version)",
		 img, t);
	omcid_oltreq_log(OMCID_LOG_NOTICE, "%s", line);
}

static enum omci_result swim_end(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp)
{
	u32 img = img_of(me);
	struct swim_dl *dl = &g_dl[img];
	u32 crc, size;
	(void)ctx;
	dl_expire(img);
	if (req->extended && req->content_len < 5) {          /* 0x4234a2: content length < 5 -> 1 */
		put_rsp(rsp, OMCI_MR_PROC_ERR, 0, 2);
		return OMCI_MR_PROC_ERR;
	}
	crc = be32_in(req, 0);
	size = be32_in(req, 4);
	if (pretend() && dl->state == SWIM_STORED) {          /* 0x4234c4 state 3 -> 0x4234c8: answer 0, state 0 */
		dl->state = SWIM_IDLE;
		if ((s32)img == (s32)g_st.instance)
			g_st.state = SWIM_IDLE;
		st_publish();
		put_rsp(rsp, OMCI_MR_OK, 0, 2);
		return OMCI_MR_OK;
	}
	if (dl->state != SWIM_DOWNLOADING) {                  /* 0x4234c4: state 0 -> 1 (no download in progress) */
		put_rsp(rsp, OMCI_MR_PROC_ERR, 0, 2);
		return OMCI_MR_PROC_ERR;
	}
	dl->armed = false;                                    /* 0x4234d6: timer stopped */
	if (ram_committed_or_active(me)) {                    /* 0x4234de / 0x4234e4 -> 3; the state stays 1 (DATA) */
		put_rsp(rsp, OMCI_MR_PARAM_ERR, 0, 2);
		return OMCI_MR_PARAM_ERR;
	}
	if (pretend()) {
		g_st.crc_known = true;
		g_st.crc_olt = crc;
		g_st.crc_ours = ~dl->crc;
	}
	if (crc != ~dl->crc || dl->size != size) {            /* 0x4234f8-0x423500 CRC, then 0x42352a-0x42352e the size -> 1 */
		dl->state = SWIM_IDLE;                            /* 0x423522 / 0x42354c (stock2's abort writes /tmp/imageN.img) */
		if (pretend()) {
			char line[200];
			bool bad_crc = crc != ~dl->crc;
			cap_stop(img, false, bad_crc ? "the CRC did not match" : "the size did not match the Start's", OMCID_SWDL_WHY_ENDED);
			g_st.state = SWIM_IDLE;
			g_st.outcome = bad_crc ? OMCID_SWDL_OUT_CRC : OMCID_SWDL_OUT_SIZE;
			g_st.t_end = now_s();
			g_st.w_end = omcid_oltreq_wall();
			stream_end(img, bad_crc ? "crc_mismatch" : "size_mismatch");
			st_publish();
			if (bad_crc)
				snprintf(line, sizeof line, "[omcid] OLT software download END: ME 7 instance %u, CRC mismatch (OLT "
					    "%08x, received %08x over %u of %u bytes): refused (answer 1)", img, crc, ~dl->crc, dl->bytes,
					    dl->size);
			else
				snprintf(line, sizeof line, "[omcid] OLT software download END: ME 7 instance %u, size %u differs from "
					    "the Start's %u: refused (answer 1)", img, size, dl->size);
			omcid_oltreq_swdl_step(OMCI_ACT_SW_DL_END, me->instance, bad_crc ? "crc_mismatch" : "size_mismatch",
					       OMCI_MR_PROC_ERR, OMCID_LOG_NOTICE, line);
		}
		put_rsp(rsp, OMCI_MR_PROC_ERR, 0, 2);
		return OMCI_MR_PROC_ERR;
	}
	if (pretend())
		return end_pretend_ok(mib, me, dl, rsp);
	/*@ REFUSE (#375): stock2 0x423552-0x4235c8: state 2, a store thread (0x4411cc -> 0x441678) and the answer 6 (busy). On
	 * our kernel that thread writes /tmp/imageN.img, fails the /proc/flashinfo check (0x440fb8 returns -1: no such file),
	 * runs `fw_setenv imageN_is_valid 1` (0x4416e2) and calls back 0x423670 with result 0: RAM is_valid 0, version zeroed,
	 * state 0 — so the re-sent End answers 1 (0x4234c4).
	 * ⛔ OMCID-FIX(swdl no store)
	 * NOT DONE (SPEC_swdownload §4; DEVIATIONS §G, #485): no /tmp/imageN.img, no image
	 * check, no `goi_store_uboot.sh`, no `mtd -e imageN write`, no `fw_setenv imageN_version` / `imageN_is_valid`. The store
	 * is refused here, at once: the callback's failure arm runs now, and this End still answers 6 as stock2's does. */
	ram_invalidate(me);
	dl->state = SWIM_IDLE;
	put_rsp(rsp, OMCI_MR_DEVICE_BUSY, 0, 2);
	return OMCI_MR_DEVICE_BUSY;
}

/* ================================================================================ Activate (22) / Commit (23)
 * stock2 0x423294 / 0x423134: content[0] = 1; a download in progress (state not 0 and not 3) -> 6; the RAM is_valid 0 -> 3;
 * else the api call (activate 0x44175c / commit 0x4417e0) -> 0 on success with the RAM is_active / is_committed swapped
 * to this instance and the MIB data sync bumped. */
static enum omci_result swim_refuse(u32 img, struct omci_rsp *rsp)
{
	struct swim_dl *dl = &g_dl[img];
	dl_expire(img);
	if (dl->state != SWIM_IDLE) {                         /* 0x4232dc-0x4232e6 / 0x42317c-0x423186 -> 6 */
		put_rsp(rsp, OMCI_MR_DEVICE_BUSY, 0, 1);
		return OMCI_MR_DEVICE_BUSY;
	}
	/*@ RAM is_valid 0 (0x4232ee / 0x423192) -> 3 — and a VALID image -> 3 as well, nothing activated or committed:
	 * ⛔ OMCID-FIX(swdl no activate) / OMCID-FIX(swdl no commit), see the two handlers. */
	put_rsp(rsp, OMCI_MR_PARAM_ERR, 0, 1);
	return OMCI_MR_PARAM_ERR;
}

/* PRETEND: the checks both actions share (state 0 or 3 only, 0x4232dc / 0x42317c; RAM is_valid, 0x4232ee / 0x423192);
 * OMCI_MR_OK when the action may proceed */
static enum omci_result pretend_gate(u32 img, const struct me *me, struct omci_rsp *rsp)
{
	struct swim_dl *dl = &g_dl[img];
	dl_expire(img);
	if (dl->state != SWIM_IDLE && dl->state != SWIM_STORED) {
		put_rsp(rsp, OMCI_MR_DEVICE_BUSY, 0, 1);
		return OMCI_MR_DEVICE_BUSY;
	}
	if (!me->data[OMCID_SWIMAGE_OFF_VALID]) {
		put_rsp(rsp, OMCI_MR_PARAM_ERR, 0, 1);
		return OMCI_MR_PARAM_ERR;
	}
	return OMCI_MR_OK;
}

/* the pretence after this action: the slots as the vendor's unit would have them in its env, the OLT's versions per
 * instance, and the real state it was made on (a new pretence takes the real snapshot; an existing one keeps its own) */
static void pretend_make(struct mib *mib, u32 active, u32 committed)
{
	struct omcid_swdl_pretend p;
	memset(&p, 0, sizeof p);
	p.valid = true;
	p.active = (u8)active;
	p.committed = (u8)committed;
	for (u32 i = 0; i < 2; i++) {
		struct me *m = mib_me_find(mib, OMCID_SWIMAGE_CLASS, (u16)i);
		if (!(g_olt & (1u << i)) || !m)
			continue;
		p.over |= (u8)(1u << i);
		memcpy(p.ver[i], m->data + OMCID_SWIMAGE_OFF_VERSION, OMCID_SWIMAGE_VERSION_LEN);
		memcpy(p.sha256[i], g_img[i].sha, 32);
		p.size[i] = g_img[i].size;
	}
	if (g_pr.valid) {
		p.basis_active = g_pr.basis_active;
		p.basis_committed = g_pr.basis_committed;
		memcpy(p.basis_valid, g_pr.basis_valid, sizeof p.basis_valid);
		memcpy(p.basis_ver, g_pr.basis_ver, sizeof p.basis_ver);
		p.since_wall_s = g_pr.since_wall_s;
	} else {
		/* the picture presented without a pretence (presented_basis: the identity's, a device's, else the real slots) */
		p.basis_active = g_basis.basis_active;
		p.basis_committed = g_basis.basis_committed;
		memcpy(p.basis_valid, g_basis.basis_valid, sizeof p.basis_valid);
		memcpy(p.basis_ver, g_basis.basis_ver, sizeof p.basis_ver);
		p.since_wall_s = omcid_oltreq_wall();
	}
	/*@ over 0: the OLT activated / committed a REAL slot (no image of its own — sudo's OLT, W868: image 0 already presented its
	 * planned version). The record then holds the slots alone; at the re-registration pretend_overlay moves only the flags and
	 * every instance keeps the version it presented, as a real ONU rebooted into that slot reports it. */
	/*@ OMCID-FIX(swdl activate keeps commit): running another image than the committed one holds for THIS boot of the unit */
	if (p.active != p.committed)
		p.boot_set = boot_now(p.boot);
	g_pr = p;
	omcid_oltreq_pretend(&g_pr);
}

static enum omci_result swim_activate(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				      const struct omci_msg *req, struct omci_rsp *rsp)
{
	u32 img = img_of(me);
	enum omci_result r;
	struct me *other;
	char ver[OMCID_OLTREQ_TEXT], line[360], cw[96];
	u8 shown[OMCID_SWIMAGE_DATA_SIZE];
	int sv = -1, rr = -1;
	u32 committed = img_of(me);
	(void)ctx; (void)req;
	if (!pretend()) {
		/*@ ⛔ OMCID-FIX(swdl no activate)
		 * NOT DONE (REFUSE mode; SPEC_swdownload §2/§4; DEVIATIONS §G, #485): stock2's 0x44175c issues FIO_ONU_REGISTER_SET {32, 0xbf200038, 0xdeadbeef} and {32, 0xbf20003c, id} (two SRAM words the boot
		 * loader reads) and `fw_setenv committed_image <id>` (0x4417ae); the two nops at 0x4417b6-b8 sit where a 4-byte call
		 * (INFERENCE: the removed reboot) fits. None of it here: the answer is 3 and no RAM attribute changes. */
		r = swim_refuse(img, rsp);
		omcid_oltreq_swdl_step(OMCI_ACT_SW_ACTIVATE, me->instance, "activate", (u8)r, OMCID_LOG_NOTICE,
				       "[omcid] OLT ACTIVATE software image refused (gpon.onu.olt_fw_download is refuse): answer 3");
		return r;
	}
	r = pretend_gate(img, me, rsp);
	if (r != OMCI_MR_OK) {
		omcid_oltreq_swdl_step(OMCI_ACT_SW_ACTIVATE, me->instance, "activate", (u8)r, OMCID_LOG_NOTICE, NULL);
		return r;
	}
	/*@ ⛔ OMCID-FIX(swdl pretend) — Activate: stock2's success arm (0x423360-0x4233b4): this instance's RAM is_active 1, the
	 * other's 0, the MIB data sync bumped, answer 0. Its api call 0x44175c is NOT made: no SRAM register, no
	 * `fw_setenv committed_image`, no reboot. Instead the PRETENCE: this slot running and committed — as the vendor's
	 * activate also commits, 0x4417a6 — or, OMCID-FIX(swdl activate keeps commit), under a model whose ONT keeps the commit,
	 * the slot committed before (the one the OLT reads committed now); saved so the next omcid start — the re-registration
	 * below — reports it; the real flash slots, the env and the running image are untouched. */
	me->data[OMCID_SWIMAGE_OFF_ACTIVE] = 1;
	other = mib_me_find(mib, OMCID_SWIMAGE_CLASS, (u16)(me->instance ^ 1u));
	if (other)
		other->data[OMCID_SWIMAGE_OFF_ACTIVE] = 0;
	mib_data_sync_bump(mib);
	if (keeps_commit()) {
		committed = me->data[OMCID_SWIMAGE_OFF_COMMITTED] == 1 ? img
			    : other && other->data[OMCID_SWIMAGE_OFF_COMMITTED] == 1 ? img ^ 1u
			    : g_pr.valid ? g_pr.committed : (g_boot.committed[1] ? 1u : 0u);
	}
	pretend_make(mib, img, committed);
	if (g_hooks.pretend_save)
		sv = g_hooks.pretend_save(g_hooks.user, &g_pr);
	if (g_hooks.reregister)
		rr = g_hooks.reregister(g_hooks.user, OMCID_SWDL_REREG_DELAY_MS, "the OLT activated a software image");
	/*@ the version the OLT was shown (W868: a real slot presents the configured version, TASKS #621 — the log named the RAM's,
	 * which the OLT never read) */
	memcpy(shown, me->data, sizeof shown);
	swimage_present(me, shown);
	(void)omcid_oltreq_escape(shown + OMCID_SWIMAGE_OFF_VERSION, OMCID_SWIMAGE_VERSION_LEN, ver, sizeof ver);
	if (committed == img)
		snprintf(cw, sizeof cw, "%u running + committed", img);
	else
		snprintf(cw, sizeof cw, "%u running, %u stays committed (as the model's ONT) until the OLT commits", img, committed);
	snprintf(line, sizeof line, "[omcid] OLT ACTIVATE image %u (\"%s\"%s): PRETENDED, nothing installed, real image %u "
		    "runs; ME 7: %s%s; %s", img, ver, (g_olt & (1u << img)) ? ", OLT's" : ", a real slot",
		    g_boot.ractive[1] ? 1u : 0u, cw, sv == 0 ? " (saved)" : " (NOT saved)",
		    rr == 0 ? "re-registering in 10 s" : "NO re-registration started");
	omcid_oltreq_swdl_step(OMCI_ACT_SW_ACTIVATE, me->instance, "activate", OMCI_MR_OK, OMCID_LOG_NOTICE, line);
	put_rsp(rsp, OMCI_MR_OK, 0, 1);
	return OMCI_MR_OK;
}

static enum omci_result swim_commit(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	u32 img = img_of(me);
	enum omci_result r;
	struct me *other;
	char line[240];
	int sv = -1;
	(void)ctx; (void)req;
	if (!pretend()) {
		/*@ ⛔ OMCID-FIX(swdl no commit)
		 * NOT DONE (REFUSE mode; SPEC_swdownload §2/§4; DEVIATIONS §G, #485): stock2's 0x4417e0 starts a thread (0x440b50) that runs `fw_setenv committed_image <id>` (0x440b94) and flips its cached
		 * is_committed. None of it here: the answer is 3 and no RAM attribute changes. */
		r = swim_refuse(img, rsp);
		omcid_oltreq_swdl_step(OMCI_ACT_SW_COMMIT, me->instance, "commit", (u8)r, OMCID_LOG_NOTICE,
				       "[omcid] OLT COMMIT software image refused (gpon.onu.olt_fw_download is refuse): answer 3");
		return r;
	}
	r = pretend_gate(img, me, rsp);
	if (r != OMCI_MR_OK) {
		omcid_oltreq_swdl_step(OMCI_ACT_SW_COMMIT, me->instance, "commit", (u8)r, OMCID_LOG_NOTICE, NULL);
		return r;
	}
	/*@ ⛔ OMCID-FIX(swdl pretend) — Commit: stock2's success arm (0x423214-0x42324e): this instance's RAM is_committed 1, the
	 * other's 0, the MIB data sync bumped, answer 0; its thread's `fw_setenv committed_image` (0x440b94) is NOT run — the
	 * pretence records the committed slot instead. */
	me->data[OMCID_SWIMAGE_OFF_COMMITTED] = 1;
	other = mib_me_find(mib, OMCID_SWIMAGE_CLASS, (u16)(me->instance ^ 1u));
	if (other)
		other->data[OMCID_SWIMAGE_OFF_COMMITTED] = 0;
	mib_data_sync_bump(mib);
	/*@ the running image the OLT was shown (a device's picture, an identity's image 0: OMCID-FIX(identity active image)), never
	 * the slot our firmware boots from */
	pretend_make(mib, g_pr.valid ? g_pr.active : (g_boot.active[1] ? 1u : 0u), img);
	if (g_hooks.pretend_save)
		sv = g_hooks.pretend_save(g_hooks.user, &g_pr);
	snprintf(line, sizeof line, "[omcid] OLT COMMIT software image %u: PRETENDED — ME 7 reports it committed%s; the U-Boot "
		    "env is not touched", img, sv == 0 ? " (saved)" : " (NOT saved: until omcid restarts)");
	omcid_oltreq_swdl_step(OMCI_ACT_SW_COMMIT, me->instance, "commit", OMCI_MR_OK, OMCID_LOG_NOTICE, line);
	put_rsp(rsp, OMCI_MR_OK, 0, 1);
	return OMCI_MR_OK;
}

/* ================================================================================ the class + registration */
/* attribute metadata: DATA, src/omcid/me_desc/omcid751_me.json "7" (all R, none W/S) */
static const struct me_attr swimage_attrs[] = {
	{ 1, OMCID_SWIMAGE_VERSION_LEN, OMCID_SWIMAGE_OFF_VERSION,   1, 0, "Version" },
	{ 2, 1,                         OMCID_SWIMAGE_OFF_COMMITTED, 1, 0, "Is committed" },
	{ 3, 1,                         OMCID_SWIMAGE_OFF_ACTIVE,    1, 0, "Is active" },
	{ 4, 1,                         OMCID_SWIMAGE_OFF_VALID,     1, 0, "Is valid" },
};

/*@ TASKS #621 (omcid_config.h "the identity"): the configured software version is what the OLT reads as attr 1 — in a Get,
 * the MIB upload and the command pipe's reads — of an instance whose RAM version is not an OLT-pushed one (g_olt: a stored
 * download, the pretence). Laid over a COPY: the stored version stays the env's / the download's, so a Start still
 * invalidates it and a store still sets it exactly as before; only what is presented changes, as the answer rules
 * software-version-image* changed it until r657 (and their olt_image hold). OMCID-FIX(identity from uci): stock2 presents
 * the env's imageN_version */
static void swimage_present(const struct me *me, u8 *data)
{
	const struct omcid_ident *id = omcid_ident_get();
	u32 img = img_of(me);
	if (!id || (me->instance >> 8) || !id->sw_set[img] || (g_olt & (1u << img)))
		return;
	memcpy(data + OMCID_SWIMAGE_OFF_VERSION, id->sw[img], OMCID_SWIMAGE_VERSION_LEN);
}

static int swimage_data_read(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data)
{
	(void)ctx;
	(void)mib;
	swimage_present(me, data);
	return 0;
}

/* stock2's generic Get (0x42a44d) on the presented copy */
static enum omci_result swimage_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				    struct omci_rsp *rsp)
{
	struct me tmp = *me;
	swimage_present(me, tmp.data);
	return omci_generic_get(ctx, mib, &tmp, req, rsp);
}

/* stock2 record 0x46f3a0 actions: 9 = 0x42a44d (generic Get), 19..23 above. No Set (every attribute is read-only), no
 * Create / Delete (the template makes `7 0` / `7 1`). me_shutdown 0x422f3d frees the internal block — ours: the group
 * reset below. */
static const struct me_class me_software_image = {
	.class_id = OMCID_SWIMAGE_CLASS, .name = "Software image",
	.attrs = swimage_attrs, .nattr = (u8)ARRAY_LEN(swimage_attrs), .data_size = OMCID_SWIMAGE_DATA_SIZE,
	.init = swimage_init, .init_ex = swimage_init_ex, .data_read = swimage_data_read,
	.actions = {
		[OMCI_ACT_GET]            = swimage_get,
		[OMCI_ACT_SW_DL_START]    = swim_start,
		[OMCI_ACT_SW_DL_SECTION]  = swim_section,
		[OMCI_ACT_SW_DL_END]      = swim_end,
		[OMCI_ACT_SW_ACTIVATE]    = swim_activate,
		[OMCI_ACT_SW_COMMIT]      = swim_commit,
	},
};

/* MIB build (ctx NULL) and MIB-Reset (ctx set): the instances go, and with them stock2's per-instance internal blocks —
 * the download state is dropped (a capture in progress is removed; a KEPT image stays for the user). The BOOT snapshot is
 * kept (stock2's static copies outlive a MIB-Reset). */
static void swimage_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	dl_reset();
}

static const struct me_class *const swimage_classes[] = { &me_software_image };
static const struct omcid_group swimage_group = {
	"swimage", swimage_classes, (u32)ARRAY_LEN(swimage_classes), NULL, 0, swimage_reset
};
OMCID_GROUP(swimage_group);
