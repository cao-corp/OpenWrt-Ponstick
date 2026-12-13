/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_sys_log.c — OUR omcid's OMCI log, the recording's ONE writer (TASKS #632 N2.6, DESIGN_N2_POLICY_STAGE.md §2.11;
 * the format and the protocol: src/common/omci_log.h). SYS tier (the daemon and the harness builds: hub_inproc, the hook test).
 *
 * What it does:
 *   · omio_record() — the in-process hook's record points (src/omcid/omcid_hook.c: every event-FIFO OMCI element
 *     as received, every send the driver accepted as sent, a notification a rule dropped, an `rmr` injection's / ubus
 *     simulate's answer omcid held) — writes one record: the whole message, the CLOCK_MONOTONIC time, who made it (the MIB's origin of the moment); then the omcid.omci ubus event (N1.0's tap) with the
 *     record's number. Until N2.6 the hook wrote a 48-byte slot into lib_hook's version-2 ring (/var/run/omci-ng/trace, created
 *     by omci_ngd --prepare) and called the tap itself.
 *   · the file: created by omcid when it is missing or not a valid log (a temp file, sized, initialised, renamed into place —
 *     a reader never sees a half-made header); a valid log is KEPT and continued (its seq goes on: a respawned omcid's records
 *     follow the crashed one's). Mapped shared; a failed open is tried again every OLOG_RETRY_EVERY records, and every
 *     OLOG_LOOK_EVERY records the path is looked at: a log removed (`rm`) or replaced under omcid is let go and a new one made,
 *     so a reader never loses the recording until omcid's next start (lib_hook's ring stayed lost until then).
 *   · TASKS #737 (W1157): every record written is handed on to the KEPT logs (omcid_sys_keep.c, src/common/omci_keep.h): the
 *     first provisioning since the boot, the latest re-provisioning and every distinct refused / unanswered OLT request, which
 *     the ring overwrites within hours. Recording off: nothing is kept either.
 *   · gpon.onu.omci_record (absent = on): omcid_log_enable(), from the policy stage's read of /etc/config/gpon (at the start,
 *     every 2-s look when the file changed, every reload) — the header's `enabled`, which omci_ngd's ngd.json and omci_trace
 *     show. Until N2.6 omci_ngd wrote that word into the ring.
 * Cost per message: one clock read (vDSO where the kernel offers one, else a system call), the record's copy (64-68 bytes for a
 * baseline message), two fences — no allocation, no lock; a stat of the path every OLOG_LOOK_EVERY records. Measured:
 * DEVIATIONS §G "omcid's own OMCI log (N2.6)". */
#include "omcid.h"
#include "../common/omci_log.h"
#include "omcid_hook.h"
#include "omci_cred.h"
#include "omcid_log.h"
#include "omcid_keep.h"
#include "slog/slog.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <syslog.h>
#include <sys/stat.h>
#include <sys/mman.h>

_Static_assert(OMCID_ORIGIN_N + 1 == OLOG_O_N, "omci_log.h names every origin");
_Static_assert(OLOG_F_EXT == OMIO_TRF_EXT && OLOG_F_DROPPED == OMIO_TRF_DROPPED && OLOG_F_INTERNAL == OMIO_TRF_INTERNAL &&
		 OLOG_F_TRUNC == OMIO_TRF_TRUNC, "the record flags are the hook's");

#define OLOG_RETRY_EVERY 32u
#define OLOG_LOOK_EVERY 256u
#define OLOG_DIR "/var/run/omci-ng"

static void *g_map;                  /* the mapped log, NULL until it maps */
static u32 g_bytes;                  /* its size */
static u64 g_dev, g_ino;             /* the file it is (OLOG_LOOK_EVERY: is the path still this file?) */
static u32 g_looks;
static u32 g_tries;                  /* records offered while it was not mapped */
static bool g_tried;
static u32 g_want = 1u;              /* gpon.onu.omci_record as last read (1 until the policy stage read the file) */
static const u8 *g_origin;           /* omcid's MIB origin of the moment (omcid.h struct mib .origin), NULL = not known */

void omcid_log_origin_ref(const u8 *origin)
{
	g_origin = origin;
}

static u32 now_parts(u32 *ms)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
		*ms = 0;
		return 0;
	}
	*ms = (u32)(ts.tv_nsec / 1000000);
	return (u32)ts.tv_sec;
}

static void *map_fd(int fd, u32 bytes)
{
	void *p = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	return p == MAP_FAILED ? NULL : p;
}

/* a valid log at OLOG_PATH, mapped; NULL when there is none (or it cannot be mapped) */
static void *open_existing(u32 *bytes, struct stat *id)
{
	struct stat st;
	void *p = NULL;
	int fd = open(OLOG_PATH, O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0);
	if (fd < 0) fd = -errno;
	if (fd < 0)
		return NULL;
	if (fstat(fd, &st) == 0 && st.st_size >= (s64)OLOG_HDR_BYTES && st.st_size <= (s64)(16u << 20)) {
		p = map_fd(fd, (u32)st.st_size);
		if (p && (olog_check(p, (u64)st.st_size) != 0 || ((const struct olog_hdr *)p)->bytes != (u32)st.st_size)) {
			munmap(p, (size_t)st.st_size);
			p = NULL;
		}
		if (p) {
			*bytes = (u32)st.st_size;
			*id = st;
		}
	}
	close(fd);
	return p;
}

/* a new log: OLOG_PATH.tmp sized, mapped, initialised, renamed into place (the mapping follows the inode) */
static void *create_new(u32 *bytes, struct stat *id)
{
	static const char tmp[] = OLOG_PATH ".tmp";
	struct timespec ts;
	void *p = NULL;
	int fd;
	(void)mkdir(OLOG_DIR, 0755);
	(void)unlink(tmp);
	fd = open(tmp, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
	if (fd < 0) fd = -errno;
	if (fd < 0)
		return NULL;
	if (ftruncate(fd, (s64)OLOG_FILE_BYTES) != 0 || !(p = map_fd(fd, OLOG_FILE_BYTES)) || fstat(fd, id) != 0) {
		if (p) munmap(p, OLOG_FILE_BYTES);
		close(fd);
		(void)unlink(tmp);
		return NULL;
	}
	close(fd);
	if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
		ts.tv_sec = 0;
	olog_init(p, OLOG_FILE_BYTES, (u32)ts.tv_sec, g_want);
	__atomic_thread_fence(__ATOMIC_RELEASE);
	if (rename(tmp, OLOG_PATH) != 0) {
		munmap(p, OLOG_FILE_BYTES);
		(void)unlink(tmp);
		return NULL;
	}
	*bytes = OLOG_FILE_BYTES;
	return p;
}

static void log_open(void)
{
	u32 bytes = 0;
	struct stat id;
	void *p;
	bool kept;
	memset(&id, 0, sizeof id);
	p = open_existing(&bytes, &id);
	kept = p != NULL;
	if (!p)
		p = create_new(&bytes, &id);
	if (!p) {
		if (!g_tried)                        /* one line, not one per retry */
			slog(LOG_DAEMON | LOG_ERR, "[omcid] OMCI log %s cannot be created; OMCI messages are not recorded",   /* N2.6-TEXT */
				  OLOG_PATH);
		g_tried = true;
		return;
	}
	g_tried = true;
	{
		struct olog_hdr *h = (struct olog_hdr *)p;
		h->starts++;
		__atomic_store_n(&h->enabled, g_want, __ATOMIC_RELAXED);
		slog(LOG_DAEMON | LOG_INFO, "[omcid] OMCI log %s %s (%u messages in it so far; recording %s)", OLOG_PATH,   /* N2.6-TEXT */
			  kept ? "continued" : "created", h->head, g_want ? "on" : "off");
	}
	g_bytes = bytes;
	g_dev = (u64)id.st_dev;
	g_ino = (u64)id.st_ino;
	g_map = p;
}

/* is OLOG_PATH still the file omcid maps? Not (removed, replaced): let it go — the next record makes a new one */
static void log_look(void)
{
	struct stat st;
	if (stat(OLOG_PATH, &st) == 0 && (u64)st.st_dev == g_dev && (u64)st.st_ino == g_ino)
		return;
	slog(LOG_DAEMON | LOG_WARNING, "[omcid] OMCI log %s was removed or replaced; recording into a new one",   /* N2.6-TEXT */
		  OLOG_PATH);
	munmap(g_map, g_bytes);
	g_map = NULL;
	g_tried = false;
	g_tries = 0;
}

void omcid_log_enable(bool on)
{
	u32 v = on ? 1u : 0u;
	if (v == g_want && (!g_map || __atomic_load_n(&((struct olog_hdr *)g_map)->enabled, __ATOMIC_RELAXED) == v))
		return;
	if (v != g_want)
		slog(LOG_DAEMON | LOG_INFO, "[omcid] OMCI recording %s (gpon.onu.omci_record)", v ? "on" : "off");   /* N2.6-TEXT */
	g_want = v;
	if (g_map)
		__atomic_store_n(&((struct olog_hdr *)g_map)->enabled, v, __ATOMIC_RELAXED);
}

/* omio_hook.h: the record points of the in-process hook */
u32 omio_record(u32 dir, u32 flags, const u8 *m, u32 len)
{
	u32 seq = 0, sec, ms, origin;
	if (!m)
		return 0;
	if (g_map && (++g_looks & (OLOG_LOOK_EVERY - 1u)) == 0u)
		log_look();
	if (!g_map) {
		if (!g_tried || (g_tries++ & (OLOG_RETRY_EVERY - 1u)) == 0u)
			log_open();
	}
	if (len >= 4u && m[3] == OMIO_DEV_EXT)
		flags |= OLOG_F_EXT;
	if (g_map && g_want) {
		sec = now_parts(&ms);
		origin = dir == OMIO_DIR_DOWN ? (u32)OMCID_ORIGIN_OLT + 1u : g_origin ? (u32)*g_origin + 1u : OLOG_O_UNKNOWN;
		seq = olog_put(g_map, dir, flags, origin, sec, ms, m, len, NULL, 0);
		/* the provisioning pins and the refused requests, kept apart from the ring for the boot */ /*@ TASKS #737 (W1157) */
		omcid_keep_record(g_map, seq, dir, flags, origin, sec, ms, m, len);
	}
	/*@ TASKS #632 N1.0: the omcid.omci event stream, at the same point, the message AS IT WAS (D38), with the record's number
	 * (0-based, as the ring's was) when it was recorded */
	if (len >= 8u && omio_inproc_tap_on())
		omio_inproc_tap(dir, m, len > 2048u ? 2048u : len, flags & (OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL),
				seq ? (s32)(seq - 1u) : -1);
	return seq;
}
