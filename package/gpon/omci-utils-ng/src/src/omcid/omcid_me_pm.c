/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_me_pm.c — handler group "pm" (TASKS #375): the performance-monitoring MEs + the PM core (intervals, thresholds,
 * Threshold-Crossing Alerts).
 *
 * Reference behaviour = stock2's omcid (md5 5a40144b). The 7.5.1 PM core (omci_pm.c in its strings) differs from 4.5.0's in
 * ways decoded here (VAs cited at each site): a 1-s PM poll, two interval sources, the Ethernet-extended control block, a
 * counter-width guess from the previous value, and the threshold plumbing. Per class (me_class record = the model JSON's
 * `record`; +0x600 init, +0x604 shutdown, +0x60c update, +0x618 counters_get, +0x61c thr_set, +0x620 TCA table, +0x628 prop):
 *   prop & 0x10 PM_INTERNAL: 135, 334, 425 (0x8012) — omcid accumulates the driver's totals itself (CURR/HIST/ABS);
 *   prop & 0x08 PM_EXTERNAL: every other PM class (0x800a) — the driver keeps the two intervals, Get reads the previous one,
 *   Get-current-data the current one (generic get @0x42a44c: interval = action != 28).
 * The me layer drives omcid_api_pm.c; nothing here touches a device.
 *
 * OUR shape (INFERENCE): the per-ME PM context (stock2's 76-B me->pm: interval buffers, thr[15], control block) is a slot in
 * a file-static table; CURR is me->data, HIST/ABS live in the slot. The 15-min swap copies instead of swapping pointers.
 * The state is dropped at MIB build (ctx NULL) and MIB-Reset (ctx set: the interval counters survive, as stock2's ctx->pm
 * does).
 */
#include "omcid_pm.h"
#include "omcid_equip.h"   /* omci_api_sync_time (one copy) */
#include "omcid_alarm.h"   /* omcid_notify_extended: the notification-format latch (ctx+4420) */
#include "omcid_pool.h"     /* the PM contexts past the static part */ /*@ W874 */
#include "omcid_persona.h"  /*@ W1293: the G-010G-R answer format (policy get_undefined 9_masks); W1297: a persona's PM class
                             * (omcid_persona_lib_of: its attributes' sources) */
#include "base/base.h"
#include <string.h>
#include <sys/socket.h>

/* ====================================================================================== attribute tables (DATA)
 * src/omcid/me_desc/omcid751_me.json: {number, size} and R/W ('S' = set-by-create -> sbc_mask); offset = cumulative size. */
#define A(n, sz, off, w, nm) { (n), (sz), (off), 1, (w), (nm) }
static const struct me_attr eth_pmhd_attrs[] = {   /* 24 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"),
	A(3, 4, 3, 0, "FCS errors"), A(4, 4, 7, 0, "Excessive collision"), A(5, 4, 11, 0, "Late collision counter"),
	A(6, 4, 15, 0, "Frames too long"), A(7, 4, 19, 0, "Buffer overflows on RX"), A(8, 4, 23, 0, "Buffer overflows on TX"),
	A(9, 4, 27, 0, "Single collision frame"), A(10, 4, 31, 0, "Multiple collision frame"), A(11, 4, 35, 0, "SQE counter"),
	A(12, 4, 39, 0, "Deferred TX counter"), A(13, 4, 43, 0, "Internal MAC TX error"), A(14, 4, 47, 0, "Carrier sense error"),
	A(15, 4, 51, 0, "Alignment error counter"), A(16, 4, 55, 0, "Internal MAX RX error"),
};
static const struct me_attr eth_pmhd2_attrs[] = {   /* 89 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "PPPoE filtered frame"),
};
static const struct me_attr eth_pmhd3_attrs[] = {   /* 296 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"),
	A(3, 4, 3, 0, "Drop events"), A(4, 4, 7, 0, "Octets"), A(5, 4, 11, 0, "Packets"), A(6, 4, 15, 0, "Broadcast packets"),
	A(7, 4, 19, 0, "Multicast packets"), A(8, 4, 23, 0, "Undersize packets"), A(9, 4, 27, 0, "Fragments"),
	A(10, 4, 31, 0, "Jabbers"), A(11, 4, 35, 0, "Packets 64 octets"), A(12, 4, 39, 0, "Packets 65 - 127 octets"),
	A(13, 4, 43, 0, "Packets 128 - 256 octets"), A(14, 4, 47, 0, "Packets 257 - 511 octets"),
	A(15, 4, 51, 0, "Packets 512 - 1023 octets"), A(16, 4, 55, 0, "Packets 1024 - 1518 octet"),
};
static const struct me_attr bridge_pmhd_attrs[] = {   /* 51 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Learning entry discard"),
};
static const struct me_attr bp_pmhd_attrs[] = {   /* 52 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Forwarded frame counter"),
	A(4, 4, 7, 0, "Delay exceeded discard"), A(5, 4, 11, 0, "MTU exceeded discard"), A(6, 4, 15, 0, "Received frame counter"),
	A(7, 4, 19, 0, "Received and discarded"),
};
static const struct me_attr gem_pmhd_attrs[] = {   /* 267 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Lost packets"),
	A(4, 4, 7, 0, "Misinserted packets"), A(5, 5, 11, 0, "Received packets"), A(6, 5, 16, 0, "Received block"),
	A(7, 5, 21, 0, "Transmitted blocks"), A(8, 4, 26, 0, "Impaired blocks"),
};
static const struct me_attr gal_pmhd_attrs[] = {   /* 276 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Discarded frames"),
};
static const struct me_attr fec_pmhd_attrs[] = {   /* 312 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Corrected bytes"),
	A(4, 4, 7, 0, "Corrected code words"), A(5, 4, 11, 0, "Uncorrectable code words"), A(6, 4, 15, 0, "Total code words"),
	A(7, 2, 19, 0, "FEC seconds"),
};
#define EFR_ATTRS(nm3, nm6, nm7, nm8, nm9, nm10) \
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Drop events"), \
	A(4, 4, 7, 0, "Octets"), A(5, 4, 11, 0, "Packets"), A(6, 4, 15, 0, nm6), A(7, 4, 19, 0, nm7), A(8, 4, 23, 0, nm8), \
	A(9, 4, 27, 0, nm9), A(10, 4, 31, 0, nm10), A(11, 4, 35, 0, "Packets 64 octets"), \
	A(12, 4, 39, 0, "Packets 65 - 127 octets"), A(13, 4, 43, 0, "Packets 128 - 255 octets"), \
	A(14, 4, 47, 0, "Packets 256 - 511 octets"), A(15, 4, 51, 0, "Packets 512 - 1023 octets"), \
	A(16, 4, 55, 0, "Packets 1024 - 1518 octet")
static const struct me_attr efr_ds_attrs[] = {   /* 321 */
	EFR_ATTRS("Drop events", "Broadcast packets", "Multicast packets", "CRC errored packets", "Undersize packets",
		  "Oversize packets"),
};
static const struct me_attr efr_us_attrs[] = {   /* 322 */
	EFR_ATTRS("Drop events", "Broadcast packets", "Multicast packets", "CRC errored packets", "Undersize packets",
		  "Oversize packets"),
};
#define EXT_ATTRS(sz) \
	A(1, 1, 0, 0, "Interval end time"), A(2, 16, 1, 1, "Control Block"), \
	A(3, sz, 17, 0, "Drop events"), A(4, sz, 17 + (sz), 0, "Octets"), A(5, sz, 17 + 2 * (sz), 0, "Frames"), \
	A(6, sz, 17 + 3 * (sz), 0, "Broadcast frames"), A(7, sz, 17 + 4 * (sz), 0, "Multicast frames"), \
	A(8, sz, 17 + 5 * (sz), 0, "CRC errored frames"), A(9, sz, 17 + 6 * (sz), 0, "Undersize frames"), \
	A(10, sz, 17 + 7 * (sz), 0, "Oversize frames"), A(11, sz, 17 + 8 * (sz), 0, "Frames 64 octets"), \
	A(12, sz, 17 + 9 * (sz), 0, "Frames 65-127 octets"), A(13, sz, 17 + 10 * (sz), 0, "Frames 128-255 octets"), \
	A(14, sz, 17 + 11 * (sz), 0, "Frames 256-511 octets"), A(15, sz, 17 + 12 * (sz), 0, "Frames 512-1023 octets"), \
	A(16, sz, 17 + 13 * (sz), 0, "Frames 1024-1518 octets")
static const struct me_attr ext_pmhd_attrs[] = { EXT_ATTRS(4) };     /* 334 */
static const struct me_attr ext_pmhd64_attrs[] = { EXT_ATTRS(8) };   /* 425 */
static const struct me_attr ctp_pmhd_attrs[] = {   /*@ 341 (+ attribute 7 from 8.19.3, TASKS #629) */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Transmitted GEM frames"),
	A(4, 4, 7, 0, "Received GEM frames"), A(5, 8, 11, 0, "Received payload bytes"),
	A(6, 8, 19, 0, "Transmitted payload bytes"), A(7, 4, 27, 0, "Encryption key errors"),
};
static const struct me_attr energy_pmhd_attrs[] = {   /* 343 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data 1/2 id"), A(3, 4, 3, 0, "Doze time"),
	A(4, 4, 7, 0, "Cyclic sleep time"), A(5, 4, 11, 0, "Energy consumed"),
};
static const struct me_attr iphost_mon_attrs[] = {   /* 135 */
	A(1, 1, 0, 0, "Interval end time"), A(2, 2, 1, 1, "Threshold data"), A(3, 4, 3, 0, "ICMP errors"),
	A(4, 4, 7, 0, "DNS errors"), A(5, 2, 11, 0, "DHCP timeouts"), A(6, 2, 13, 0, "IP address conflict"),
	A(7, 2, 15, 0, "Out of memory"), A(8, 2, 17, 0, "Internal error"),
};
static const struct me_attr thr1_attrs[] = {   /* 273 */
	A(1, 4, 0, 1, "Threshold value 1"), A(2, 4, 4, 1, "Threshold value 2"), A(3, 4, 8, 1, "Threshold value 3"),
	A(4, 4, 12, 1, "Threshold value 4"), A(5, 4, 16, 1, "Threshold value 5"), A(6, 4, 20, 1, "Threshold value 6"),
	A(7, 4, 24, 1, "Threshold value 7"),
};
static const struct me_attr thr2_attrs[] = {   /* 274 */
	A(1, 4, 0, 1, "Threshold value 8"), A(2, 4, 4, 1, "Threshold value 9"), A(3, 4, 8, 1, "Threshold value 10"),
	A(4, 4, 12, 1, "Threshold value 11"), A(5, 4, 16, 1, "Threshold value 12"), A(6, 4, 20, 1, "Threshold value 13"),
	A(7, 4, 24, 1, "Threshold value 14"),
};
#undef A

/*@ the TCA tables (DATA: the me_class +0x620 tables, 3-byte entries {TCA number, attribute, threshold value number}) —
 * only the INTERNAL classes consult theirs (pm_me_counters_get @0x40f288: thr_set != NULL && INTERNAL) */
struct pm_tca { u8 tca, attr, thr; };
static const struct pm_tca tca_ext[] = { { 0, 3, 1 }, { 1, 8, 2 }, { 2, 9, 3 }, { 3, 10, 4 } };          /* 0x45af20/0x45b5c0 */
static const struct pm_tca tca_iphost[] = { { 1, 3, 1 }, { 2, 4, 2 }, { 3, 5, 3 }, { 4, 6, 4 }, { 5, 7, 5 }, { 6, 8, 6 } };
                                                                                                       /* 0x461c80 */
/* ============================================================================================ the PM state */
#define PM_SLOTS     128u   /*@ PM contexts in the STATIC part (W874: then omcid_pool.h chunks under the memory floor — stock2
                             * mallocs each ME's PM context, 76 B @0x40f928 + its intervals, with no count limit; a refused one
                             * answers the Create 6 as stock2's -4 does. OMCID-FIX(pm contexts under the memory floor)) */
#define PM_DATA_MAX  132u   /* the widest PM ME: 425 = 1 + 16 + 14 x 8 = 129 B */
#define PM_THR_NUM    15u   /*@ DATA: 4.5.0 PM_THR_NUM; stock2 copies 15 words (default_me_thr_set @0x40f7ee: `cmpi v0,15`) */
#define PM_BITMAP     28u   /*@ the OMCI alarm bitmap (alarm_set @0x429044 bounds the alarm number < 224) */
struct pm_slot {
	bool used;               /* slots 0 .. nslot-1 (the pool's held flag) */
	u16 cls, inst;
	u8 hist[PM_DATA_MAX];    /* INTERNAL: the previous interval (stock2 pm->interval[1]) */
	u8 abs[PM_DATA_MAX];     /* INTERNAL: the last absolute driver snapshot (pm->interval[2]) */
	u32 thr[PM_THR_NUM];     /* INTERNAL: the thresholds default_me_thr_set copies (pm+12) */
	u8 ctrl[16];             /*@ 334/425: the control block (pm+72; read back by attribute 2's get handler @0x40fb58) */
	u8 tca[PM_BITMAP];       /* the TCA bits (stock2 keeps them in the ME's alarm bitmap, me+16) */
};
static struct {
	u8 iet;                  /* the interval end time (stock2 ctx+1936) */
	u32 acc_ms;              /* the PM thread's millisecond accumulator (ctx+1932) */
	u8 ev_cnt;               /* the omci_api interval counter the driver event reports (api+15050) */
	u32 nslot;               /*@ slots in creation order (stock2's PM list is append-at-tail, @0x40fa5a) */
	struct pm_slot slot[PM_SLOTS];   /* the static part; slot i of the pool below (pm_slots) */
	omcid_pm_notify_fn notify;
	void *nuser;
	bool ext_fmt;
	omcid_pm_iphost_fn iph;
	void *iuser;
} pm;

/* ------------------------------------------------------------------------------------------------- byte helpers */
static u64 rdn(const u8 *p, u8 n)
{
	u64 v = 0;
	for (u8 i = 0; i < n; i++)
		v = v << 8 | p[i];
	return v;
}
static void wrn(u8 *p, u8 n, u64 v)
{
	for (int i = n - 1; i >= 0; i--) {
		p[i] = (u8)v;
		v >>= 8;
	}
}

static const struct me_attr *attr_of(const struct me_class *cls, u8 n)
{
	if (!cls)
		return NULL;
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

static bool is_internal(u16 cls) { return cls == PM_CLS_IPHOST_MON || cls == PM_CLS_EXT_PMHD || cls == PM_CLS_EXT_PMHD64; }
static bool is_ext(u16 cls) { return cls == PM_CLS_EXT_PMHD || cls == PM_CLS_EXT_PMHD64; }
static bool is_thr(u16 cls) { return cls == PM_CLS_THR1 || cls == PM_CLS_THR2; }

static struct omcid_pool pm_slots = OMCID_POOL_OVER(pm.slot, struct pm_slot, used, "PM: an ME's context");
static struct pm_slot *slot_at(u32 i) { return omcid_pool_at(&pm_slots, i); }

static struct pm_slot *slot_of(const struct me *me)
{
	for (u32 i = 0; i < pm.nslot; i++)
		if (slot_at(i)->cls == me->class_id && slot_at(i)->inst == me->instance)
			return slot_at(i);
	return NULL;
}

static struct pm_slot *slot_new(const struct me *me)
{
	struct pm_slot *s;
	if (pm.nslot >= omcid_pool_cap(&pm_slots) && omcid_pool_grow(&pm_slots) != 0)
		return NULL;   /*@ OMCID-FIX(pm contexts under the memory floor): the floor refused a chunk */
	s = slot_at(pm.nslot++);
	memset(s, 0, sizeof *s);
	s->used = true;
	s->cls = me->class_id;
	s->inst = me->instance;
	return s;
}

static void slot_free(const struct me *me)
{
	for (u32 i = 0; i < pm.nslot; i++) {
		if (slot_at(i)->cls != me->class_id || slot_at(i)->inst != me->instance)
			continue;
		for (u32 j = i + 1; j < pm.nslot; j++)
			*slot_at(j - 1) = *slot_at(j);
		pm.nslot--;
		slot_at(pm.nslot)->used = false;
		return;
	}
}

/*@ the 15-min mode test (DATA: @0x40eedc): a non-extended PM ME always; 334/425 only when the control fields' bit 1 (LSB,
 * "continuous accumulation") is clear — G.988 9.3.32 control fields */
static bool fifteen_min(const struct pm_slot *s)
{
	return !s || !is_ext(s->cls) || !(get_be16(s->ctrl + 10) & 1u);
}

/* the Threshold data 1/2 id this ME points at (attribute 2; for 334/425 the first two control-block bytes — the same bytes) */
static u16 thr_id(const struct me *me) { return get_be16(me->data + 1); }

/* ============================================================================================ TCA outbound */
void omcid_pm_set_notify(omcid_pm_notify_fn fn, void *user, bool extended)
{
	pm.notify = fn;
	pm.nuser = user;
	pm.ext_fmt = extended;
}

void omcid_pm_set_iphost_source(omcid_pm_iphost_fn fn, void *user)
{
	pm.iph = fn;
	pm.iuser = user;
}

/*@ ME 135's counters on the unit (omcid_pm.h; W986). DATA, stock2's reader @0x419240 and its /proc helper @0x419050:
 * fopen(path) (fails -> -1), fgets(strlen(prefix)+1) + strncmp(prefix) until the SECOND line that starts with the prefix (the
 * first is the header), then fscanf("%lu") col+1 times (a short read -> -2); EOF before that second line -> 0 with the value 0.
 * Called as ("/proc/net/snmp", "Icmp:", col 1 -> ICMP errors), ("/proc/net/netstat", "TcpExt:", col 60 -> "Out of Memory
 * error counter"), then uci omci.default.status_file (missing -> the whole read fails) and its ip_conflicts.<if> /
 * dhcp_timeouts.<if> (missing -> 0); the 0x41932c arm stores them as attributes 3..8 (4, 4, 2, 2, 2, 2 bytes), the DNS and
 * internal-error words left at the 0 the reader wrote. Col 1 of Icmp is InErrors on both kernels; col 60 of TcpExt is
 * TCPAbortOnMemory on stock2's 3.10.108 (its own name table, in order) and TCPMemoryPressures on our 6.18 (net/ipv4/proc.c
 * snmp4_net_list: TCPAbortOnMemory is 56), so ours looks the counter up by its NAME in the header line —
 * OMCID-FIX(iphost pm source), with the status file's two counters (omcid_pm.h). */
static const char *line_end(const char *p)
{
	const char *e = strchr(p, '\n');
	return e ? e : p + strlen(p);
}

/* the next blank-separated token of [*p, e): its start and length (0 = none left) */
static u32 next_tok(const char **p, const char *e, const char **tok)
{
	const char *s = *p;
	while (s < e && (*s == ' ' || *s == '\t'))
		s++;
	*tok = s;
	while (s < e && *s != ' ' && *s != '\t')
		s++;
	*p = s;
	return (u32)(s - *tok);
}

int omcid_pm_proc_counter(const char *text, const char *prefix, const char *name, u32 *out)
{
	const char *p = text, *hdr = NULL, *hdr_e = NULL;
	size_t pl = strlen(prefix), nl = strlen(name);
	*out = 0;
	while (p && *p) {
		const char *e = line_end(p), *q, *t;
		u32 n, k = 0, want;
		bool found = false;
		if ((size_t)(e - p) < pl || memcmp(p, prefix, pl) != 0) {
			p = *e ? e + 1 : e;
			continue;
		}
		if (!hdr) {
			hdr = p + pl;
			hdr_e = e;
			p = *e ? e + 1 : e;
			continue;
		}
		for (q = hdr; (n = next_tok(&q, hdr_e, &t)) != 0; k++)
			if (n == nl && memcmp(t, name, nl) == 0) {
				found = true;
				break;
			}
		if (!found)
			return 1;
		want = k;
		q = p + pl;
		for (k = 0; k <= want; k++)
			if ((n = next_tok(&q, e, &t)) == 0)
				return -1;
		{
			u64 v = 0;
			for (u32 i = 0; i < n; i++) {
				if (t[i] < '0' || t[i] > '9')
					return -1;
				v = v * 10u + (u64)(t[i] - '0');
				if (v > 0xffffffffull)
					v = 0xffffffffull;   /* the kernel prints unsigned long: 32 bits here */
			}
			*out = (u32)v;
		}
		return 0;
	}
	return 1;
}

static char iph_text[8192];   /* /proc/net/netstat is 2.8 KiB on 6.18 (r660 tester capture); a bigger file fails the read */

int omcid_pm_iphost_proc(u16 iphost_me, u32 out[6], void *user)
{
	const struct omcid_pm_iphost_files *f = user;
	(void)iphost_me;   /*@ stock2 uses it only for the status file's keys (the IP host's interface, @0x4183a0) */
	memset(out, 0, 6 * sizeof *out);
	if (!f || !f->read)
		return -1;
	if (f->read("/proc/net/snmp", iph_text, sizeof iph_text, f->user) < 0 ||
	    omcid_pm_proc_counter(iph_text, "Icmp:", "InErrors", &out[0]) < 0)
		return -1;
	if (f->read("/proc/net/netstat", iph_text, sizeof iph_text, f->user) < 0 ||
	    omcid_pm_proc_counter(iph_text, "TcpExt:", "TCPAbortOnMemory", &out[4]) < 0)
		return -1;
	return 0;
}

u8 omcid_pm_interval_end_time(void) { return pm.iet; }

/*@ DATA (stock2 alarm builder @0x40a2f0, reached from tca_send @0x40a448 with the 5th argument — the alarm sequence number — 0):
 * TCI 0, MT 0x10 (alarm, AR/AK 0), the ME's class and instance, the 28-byte bitmap; baseline (device id 0x0A): bytes 36..38
 * zero, byte 39 = seq 0, then the 0x00000028 trailer + MIC; extended (0x0B, chosen when the ctx byte @+4420 == 11): length
 * 0x001D @8, bitmap @10..37, seq @38, MIC. */
int omcid_pm_tca_frame(u8 *buf, u32 cap, bool extended, u16 class_id, u16 instance, const u8 bitmap[PM_BITMAP])
{
	struct omci_rsp r;
	u32 len = 0;
	int rc;
	memset(&r, 0, sizeof r);
	r.tci = 0;
	r.mt = 0x10u;
	r.dev_id = extended ? OMCI_DEV_EXTENDED : OMCI_DEV_BASELINE;
	r.extended = extended;
	r.class_id = class_id;
	r.instance = instance;
	memcpy(r.content, bitmap, PM_BITMAP);
	r.clen = extended ? PM_BITMAP + 1u : OMCI_BASELINE_CONTENT;   /* + seq 0; baseline: 3 zero bytes + seq 0 */
	rc = omci_rsp_finalize(&r, buf, cap, &len);
	return rc != 0 ? rc : (int)len;
}

static int tca_send(struct omci_ctx *ctx, const struct me *me, const u8 bitmap[PM_BITMAP])
{
	u8 f[64];
	/*@ the format is read AT SEND TIME from the latch an accepted extended request sets (stock2 tca_send @0x40a448 ->
	 * the builder tests ctx+4420 == 11 — the alarm group's omcid_notify_extended; framework merge 2026-10-14: this took a
	 * flag fixed when the daemon wired the hook). The setter's flag still forces extended (tests). */
	int n = omcid_pm_tca_frame(f, sizeof f, pm.ext_fmt || omcid_notify_extended(), me->class_id, me->instance, bitmap);
	if (n < 0)
		return n;
	return pm.notify ? pm.notify(ctx, f, (u32)n, pm.nuser) : 0;
}

static bool bitmap_empty(const u8 *b)
{
	for (u32 i = 0; i < PM_BITMAP; i++)
		if (b[i])
			return false;
	return true;
}

/*@ me_alarm_set's PM arm (DATA: @0x40b2bc): nothing if the bit already has that state; else set/clear it in the ME's bitmap
 * and send a TCA whose bitmap holds ONLY that bit, SET — for a clear too ("TCA #%u is off" @0x40b3ac still builds the
 * bitmap with alarm_set(.., true) @0x40b3b8; 4.5.0 l.537 the same). Kept faithful: the clear-notification content is the
 * open G.988 question this group reports, not a decided defect.
 * OMCID-FIX(tca kept on a failed send) — W1433 AU6: stock2 changes the bit BEFORE the send (@0x40b2bc), so a TCA whose frame did not leave (the TX path failing, e.g. the line down at that moment) is never sent: the next check finds
 * the bit already in that state. Ours changes the bit only after the send succeeded; a failed one is sent at the next check. */
static int tca_set(struct omci_ctx *ctx, struct pm_slot *s, const struct me *me, u8 num, bool active)
{
	u8 bm[PM_BITMAP];
	u8 bit = (u8)(1u << (7u - (num & 7u)));
	bool cur;
	if (num >= PM_BITMAP * 8u)
		return -2;   /* DATA: alarm_set returns -2 (BOUNDS) for an alarm >= 224 */
	cur = (s->tca[num >> 3] & bit) != 0;
	int rc;
	if (cur == active)
		return 0;
	memset(bm, 0, sizeof bm);
	bm[num >> 3] = bit;
	rc = tca_send(ctx, me, bm);
	if (rc != 0)
		return rc;   /*@ OMCID-FIX(tca kept on a failed send): the bit unchanged, the next check sends it again */
	if (active)
		s->tca[num >> 3] |= bit;
	else
		s->tca[num >> 3] &= (u8)~bit;
	return 0;
}

/* ================================================================================ counter fetch per class
 * Each writes the class's counter attributes into `data` (me->data for an EXTERNAL class, the slot's ABS buffer for an
 * INTERNAL one), exactly as stock2's me_counters_get does: the LOW 32 bits of each u64 into a 4-byte attribute, 5 bytes /
 * 8 bytes where the attribute is that wide. Returns 0 or <0 (-13 = OMCI_ERROR_DRV, stock2's "DRV ERR(%d) Can't get
 * counters"). */
#define PM_ERR_DRV (-13)
#define PM_ERR_NOT_FOUND (-11)
#define PM_ERR_INVALID (-14)

/*@ the GEM port index of the CTP this PM ME watches (instance = the CTP's): its map entry (stock2 mapper type 19 inside the api
 * calls @0x43bb26 / @0x43bc0a — no ME lookup, no ioctl); a miss is the api's error -> -13 */
static int fetch_gpix(struct omci_ctx *ctx, struct mib *mib, u16 ctp_inst, u32 *gpix)
{
	(void)mib;
	return omci_pm_gemctp_gpix(ctx, ctp_inst, gpix) == 0 ? 0 : PM_ERR_DRV;
}

static int me_attr_u(struct mib *mib, u16 cls, u16 inst, u8 n, u32 *v)
{
	const struct me *m = mib_me_find(mib, cls, inst);
	const struct me_attr *a;
	if (!m)
		return PM_ERR_NOT_FOUND;
	a = attr_of(m->cls, n);
	if (!a)
		return PM_ERR_INVALID;
	*v = (u32)rdn(m->data + a->offset, a->size);
	return 0;
}

/*@ ===================================================================== W1297: a persona's PM class (omcid_pm.h) */
static const char *const PMSRC_WORD[OMCID_PMSRC__N] = { NULL, "gem.rx_frames.sum", "gem.tx_frames.sum" };

const char *omcid_pm_source_word(u8 id) { return id < OMCID_PMSRC__N ? PMSRC_WORD[id] : NULL; }

/* each attribute with a source reads the sum over every GEM port network CTP with a GEM port (its map entry; one not mapped yet
 * carries no traffic, as a port that sent MecMgr no indication adds nothing), at its width */
static int persona_fetch(struct omci_ctx *ctx, struct mib *mib, struct me *me, bool curr, u8 *data)
{
	const struct omcid_lib_class *lc = omcid_persona_lib_of(me->cls);
	u64 sum[OMCID_PMSRC__N] = { 0 };
	bool need = false;
	if (!lc || !lc->pm)
		return 0;
	for (u8 n = 1; n <= 16; n++)
		need |= lc->src[n - 1] != OMCID_PMSRC_NONE;
	for (struct me *g = need ? mib_me_next(mib, 268, NULL) : NULL; g; g = mib_me_next(mib, 268, g)) {
		u32 gpix, lost = 0;
		u64 txf = 0, rxf = 0, rxb = 0, txb = 0;
		if (omci_pm_gemctp_gpix(ctx, g->instance, &gpix) != 0)
			continue;
		if (omci_api_gem_port_pmhd_cnt_get(ctx, gpix, false, curr, &txf, &rxf, &rxb, &txb, &lost) != 0)
			return PM_ERR_DRV;
		sum[OMCID_PMSRC_GEM_RXF_SUM] += rxf;
		sum[OMCID_PMSRC_GEM_TXF_SUM] += txf;
	}
	for (u8 n = 3; n <= 16; n++) {
		const struct me_attr *a = attr_of(me->cls, n);
		u8 s = lc->src[n - 1];
		if (a && s)
			wrn(data + a->offset, a->size, sum[s] & (a->size >= 8 ? ~0ull : ((1ull << (8u * a->size)) - 1u)));
	}
	return 0;
}

static int counters_fetch(struct omci_ctx *ctx, struct mib *mib, struct me *me, bool curr, u8 *data, struct pm_slot *s)
{
	u64 o[14];
	u16 id = me->instance;
	int rc = 0;
	switch (me->class_id) {
	case PM_CLS_ETH_PMHD:      /*@ me_counters_get @0x4139c0 */
	case PM_CLS_ETH_PMHD3:     /*@ @0x414c10 */
	case PM_CLS_EFR_DS:        /*@ @0x413508 */
	case PM_CLS_EFR_US:        /*@ @0x415008 */
		rc = me->class_id == PM_CLS_ETH_PMHD ? omci_api_ethernet_pmhd_cnt_get(ctx, id, curr, false, o) :
		     me->class_id == PM_CLS_ETH_PMHD3 ? omci_api_ethernet_pmhd3_cnt_get(ctx, id, curr, false, o) :
		     me->class_id == PM_CLS_EFR_DS ? omci_api_ethernet_ds_pmhd_cnt_get(ctx, id, curr, false, o) :
		     omci_api_ethernet_us_pmhd_cnt_get(ctx, id, curr, false, o);
		if (rc != 0)
			return PM_ERR_DRV;
		for (u32 k = 0; k < 14u; k++)
			set_be32(data + 3 + 4 * k, (u32)o[k]);
		return 0;
	case PM_CLS_ETH_PMHD2:     /*@ @0x414998 */
		if (omci_api_ethernet_pmhd2_cnt_get(ctx, id, curr, false, &o[0]) != 0)
			return PM_ERR_DRV;
		set_be32(data + 3, (u32)o[0]);
		return 0;
	case PM_CLS_BRIDGE_PMHD: { /*@ @0x4198e0: (api, me, reset 0, curr) */
		u32 v = 0;
		if (omci_api_mac_bridge_pmhd_cnt_get(ctx, id, false, curr, &v) != 0)
			return PM_ERR_DRV;
		set_be32(data + 3, v);
		return 0;
	}
	case PM_CLS_BP_PMHD: {     /*@ @0x41b284 */
		u64 fwd, delay, recv, rdisc, mtu = 0;
		u32 tp_type, tp_ptr;
		if (omci_api_mac_bridge_port_pmhd_cnt_get(ctx, id, curr, false, &fwd, &delay, &recv, &rdisc) != 0)
			return PM_ERR_DRV;
		set_be32(data + 3, (u32)fwd);
		set_be32(data + 7, (u32)delay);
		set_be32(data + 15, (u32)recv);
		set_be32(data + 19, (u32)rdisc);
		/*@ MTU exceeded (@0x41b334..0x41b3ee): the bridge port ME 47 (same instance) — a failed lookup fails the fetch;
		 * TP type (attr 3) != 1 -> 0; else the PPTP UNI (attr 4) LAN oversized frames */
		rc = me_attr_u(mib, 47, id, 3, &tp_type);
		if (rc != 0)
			return rc;
		if (tp_type != 1u) {
			set_be32(data + 11, 0);
			return 0;
		}
		rc = me_attr_u(mib, 47, id, 4, &tp_ptr);
		if (rc != 0)
			return rc;
		if (omci_api_mac_bridge_port_eth_pmhd_mtu_exceeded_discard_cnt_get(ctx, (u16)tp_ptr, curr, false, &mtu) != 0)
			return PM_ERR_DRV;
		set_be32(data + 11, (u32)mtu);
		return 0;
	}
	case PM_CLS_GEM_PMHD: {    /*@ @0x417fac: attributes 4 and 8 zeroed first; 5/6/7 are 40-bit */
		u32 gpix, lost = 0;
		u64 rxf = 0, rxb = 0, txb = 0;
		set_be32(data + 7, 0);
		set_be32(data + 26, 0);
		if (fetch_gpix(ctx, mib, id, &gpix) != 0 ||
		    omci_api_gem_port_pmhd_cnt_get(ctx, gpix, false, curr, NULL, &rxf, &rxb, &txb, &lost) != 0)
			return PM_ERR_DRV;
		wrn(data + 11, 5, rxf);
		wrn(data + 16, 5, rxb);
		wrn(data + 21, 5, txb);
		set_be32(data + 3, lost);
		return 0;
	}
	case PM_CLS_CTP_PMHD: {    /*@ @0x417d24: 3/4 low 32 bits, 5/6 the whole u64 */
		u32 gpix;
		u64 txf, rxf, rxb, txb;
		if (fetch_gpix(ctx, mib, id, &gpix) != 0 ||
		    omci_api_gem_port_pmhd_cnt_get(ctx, gpix, false, curr, &txf, &rxf, &rxb, &txb, NULL) != 0)
			return PM_ERR_DRV;
		wrn(data + 11, 8, rxb);
		wrn(data + 19, 8, txb);
		set_be32(data + 3, (u32)txf);
		set_be32(data + 7, (u32)rxf);
		/*@ OMCID-FIX(gem ctp pmhd key errors) — attribute 7 "Encryption key errors" (G.988; stock2's record 0x45f7c0 has 6
		 * attributes, so the live unit's Huawei OLT's Get / Get current data of it is answered 1 — x12 in the r605
		 * recording). MaxLinear omcid 8.19.3 fills it from its PON adapter's key-error counter (cnt_get 0x5cde0: the
		 * 7th output, zero-initialised @0x5ce68, stored @0x5cf60-0x5cf68). 7.5.1's driver counts none: gtc_counter_get's
		 * 21 u64 counters (bip, hec_*, bwmap_*, fec_*, tx/rx_gem_*, omci_drop, drop, rx_oversized_frames, allocations_*,
		 * mod_onu.ko's own help text), FIO_GPE_GEM_COUNTER_GET's 4 (rx/tx frames and bytes) and no other ioctl, alarm or
		 * proc file names a key or decryption error (DATA: W203 §5.2, re-derived W243 B§2.4, and the help-text field
		 * census of #629) — so it answers 0, the count of key errors the ONU can see: none. */
		set_be32(data + 27, 0);
		return 0;
	}
	case PM_CLS_GAL_PMHD:      /*@ @0x416d18 */
		if (omci_api_gal_ethernet_pmhd_cnt_get(ctx, id, curr, false, &o[0]) != 0)
			return PM_ERR_DRV;
		set_be32(data + 3, (u32)o[0]);
		return 0;
	case PM_CLS_FEC_PMHD: {    /*@ @0x416a34: the (zero-initialised) outputs are stored BEFORE the result is checked */
		u32 f[4] = { 0, 0, 0, 0 };
		u16 secs = 0;
		rc = omci_api_fec_pmhd_cnt_get(ctx, id, false, curr, f, &secs);
		for (u32 k = 0; k < 4u; k++)
			set_be32(data + 3 + 4 * k, f[k]);
		set_be16(data + 19, secs);
		return rc != 0 ? PM_ERR_DRV : 0;
	}
	case PM_CLS_ENERGY_PMHD:   /*@ @0x427384: attribute 5 (energy consumed) is never written */
		if (omci_api_energy_consumption_pmhd_cnt_get(ctx, id, curr, false, &o[0], &o[1]) != 0)
			return PM_ERR_DRV;
		set_be32(data + 3, (u32)o[0]);
		set_be32(data + 7, (u32)o[1]);
		return 0;
	case PM_CLS_EXT_PMHD:      /*@ @0x413f08 (the interval is ignored: always the totals) */
	case PM_CLS_EXT_PMHD64: {  /*@ @0x4143e8 */
		u8 sz = me->class_id == PM_CLS_EXT_PMHD ? 4 : 8;
		u8 dir = (get_be16(s->ctrl + 10) & 2u) ? 2 : 1;   /*@ control fields bit 2: 0 upstream, 1 downstream (@0x413f3e) */
		rc = omci_api_eth_ext_pmhd_total_cnt_get(ctx, get_be16(s->ctrl + 2), get_be16(s->ctrl + 4), dir, o);
		if (rc == PM_EXT_UNAVAILABLE)
			return 0;   /*@ "Counters unavailable" @0x413f6a: the data is left as it was, success */
		if (rc != 0)
			return PM_ERR_DRV;
		for (u32 k = 0; k < 14u; k++)
			wrn(data + 17 + sz * k, sz, o[k]);
		return 0;
	}
	case PM_CLS_IPHOST_MON: {  /*@ @0x41932c via the reader @0x419240 */
		u32 v[6] = { 0, 0, 0, 0, 0, 0 };
		if (!pm.iph || pm.iph(me->instance, v, pm.iuser) != 0)
			return PM_ERR_DRV;
		set_be32(data + 3, v[0]);
		set_be32(data + 7, v[1]);
		set_be16(data + 11, (u16)v[2]);
		set_be16(data + 13, (u16)v[3]);
		set_be16(data + 15, (u16)v[4]);
		set_be16(data + 17, (u16)v[5]);
		return 0;
	}
	default:
		return persona_fetch(ctx, mib, me, curr, data);
	}
}

/*@ ========================================================================== the INTERNAL accumulation + TCA check
 * DATA: pm_me_counters_get @0x40ef04 (INTERNAL arm). */
static u64 wrap_max(u64 old)
{
	/*@ DATA @0x40f07a-0x40f0d2: the counter width is guessed from the PREVIOUS value. OMCID-FIX(pm wrap 40-bit): for
	 * 2^32 <= old < 2^40 stock2 picks 0x00000000_ffffffff (`li v0,0` @0x40f09c), below old, so a 40/64-bit counter that
	 * went backwards adds ~2^64; ours picks 0xff_ffffffff, the step its sibling arms follow. */
	u32 hi = (u32)(old >> 32), lo = (u32)old;
	if (hi == 0) {
		if (lo < 0x100u)
			return 0xffull;
		if (lo < 0x10000u)
			return 0xffffull;
		if (lo <= 0xffffffu)
			return 0xffffffull;
		return 0xffffffffull;
	}
	if (hi < 0x100u)
		return 0xffffffffffull;
	if (hi < 0x10000u)
		return 0xffffffffffffull;
	if (hi <= 0xffffffu)
		return 0xffffffffffffffull;
	return ~0ull;
}

static u64 size_mask(u8 sz) { return sz >= 8 ? ~0ull : ((1ull << (8u * sz)) - 1u); }

/*@ the extended "disable" bit tests (DATA: accumulation disable ctrl[6..7] @0x40efc0, TCA disable ctrl[8..9] @0x40f2e0;
 * bit 15 (value 1 << 14) = the global disable). OMCID-FIX(ext pm disable bits): stock2 shifts the field right by
 * (1 << n) — `sllv a2,a1` then `srav v0,a2` — instead of n, so it tests the wrong bit (attribute 4's bit for attribute 3,
 * bit 0 for attributes >= 8); pm_me_ctrl_block_set @0x40fd8e tests the same TCA field with `srav` by n, correctly. */
static bool ext_disabled(u16 field, u32 n)
{
	return ((field >> n) & 1u) || ((field >> 14) & 1u);
}

static void tca_check(struct omci_ctx *ctx, struct pm_slot *s, struct me *me)
{
	const struct pm_tca *t = me->class_id == PM_CLS_IPHOST_MON ? tca_iphost : tca_ext;
	u32 n = me->class_id == PM_CLS_IPHOST_MON ? ARRAY_LEN(tca_iphost) : ARRAY_LEN(tca_ext);
	/*@ OMCID-FIX(tca table terminator): stock2 stops the walk at the first entry with ANY zero field (@0x40f2b4-0x40f2c8)
	 * and bounds (TCA number - 1) < 14 (@0x40f2cc). G.988 numbers 334/425's TCAs from 0 — the entry {0, 3, 1} that opens
	 * their table is the terminator, so stock2 never sends an Ethernet-extended TCA. Ours walks the table (an all-zero entry
	 * would end it), bounds the threshold number to 1..14 and the TCA number to the 224-bit bitmap. */
	for (u32 i = 0; i < n; i++) {
		const struct me_attr *a = attr_of(me->cls, t[i].attr);
		u64 val;
		u32 thr;
		if (t[i].attr == 0 || t[i].thr < 1u || t[i].thr > 14u || !a)
			continue;
		if (is_ext(me->class_id) && ext_disabled(get_be16(s->ctrl + 8), t[i].thr - 1u))
			continue;
		val = rdn(me->data + a->offset, a->size);
		thr = s->thr[t[i].thr - 1u];
		if (thr == 0u)
			continue;   /*@ "don't trigger TCA for zero" (4.5.0 l.205; stock2 `beqz s0` @0x40f358) */
		if (val > thr)
			(void)tca_set(ctx, s, me, t[i].tca, true);
	}
}

/* INTERNAL: snapshot ABS, fetch the totals into ABS, add the wrap-aware difference to CURR (me->data) saturating at the
 * attribute's width, then the TCA check. end = the interval-end call (OMCI_PM_INTERVAL_END = 4). */
static int internal_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, struct pm_slot *s)
{
	u8 old[PM_DATA_MAX];
	int rc;
	memcpy(old, s->abs, sizeof old);
	rc = counters_fetch(ctx, mib, me, false, s->abs, s);
	if (rc != 0)
		return rc;
	for (u8 n = 3; n <= 16; n++) {
		const struct me_attr *a = attr_of(me->cls, n);
		u64 nv, ov, cv, diff, sum, m;
		if (!a)
			continue;
		if (is_ext(me->class_id) && ext_disabled(get_be16(s->ctrl + 6), n - 3u))
			continue;   /*@ "counter #%u accumulation disabled, skip" @0x40efee */
		nv = rdn(s->abs + a->offset, a->size);
		ov = rdn(old + a->offset, a->size);
		cv = rdn(me->data + a->offset, a->size);
		if (nv == ov)
			diff = 0;
		else if (nv > ov)
			diff = nv - ov;
		else
			diff = wrap_max(ov) - ov + nv + 1u;
		m = size_mask(a->size);
		sum = cv + diff;
		if (a->size >= 8 ? sum < cv : (sum & m) < (cv & m))
			sum = m;   /*@ saturate (4.5.0 attr_add; stock2 @0x40f148 jump table per size) */
		wrn(me->data + a->offset, a->size, sum & m);
	}
	tca_check(ctx, s, me);
	return 0;
}

/*@ counters sync (DATA: @0x40fae8 — reset CURR and HIST, select ABS, counters_get(ABS) into it, select CURR): the absolute
 * baseline after which the next update adds only what is new */
static void internal_sync(struct omci_ctx *ctx, struct mib *mib, struct me *me, struct pm_slot *s)
{
	for (u8 n = 3; n <= 16; n++) {
		const struct me_attr *a = attr_of(me->cls, n);
		if (!a)
			continue;
		wrn(me->data + a->offset, a->size, 0);
		wrn(s->hist + a->offset, a->size, 0);
	}
	(void)counters_fetch(ctx, mib, me, false, s->abs, s);
}

/* ============================================================================================ thresholds */
/*@ the class thr_set (+0x61c). INTERNAL classes use default_me_thr_set @0x40f7cc (copy the 15 words); 52 and 321 also carry
 * default_me_thr_set but are EXTERNAL, so stock2 drops their thresholds ("Setting %s for external PM ME doesn't make any
 * sense" @0x40ee0e); 343's is a stub (@0x427200). */
static int class_thr_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u32 thr[PM_THR_NUM])
{
	u16 id = me->instance;
	u32 gpix;
	int rc = 0;
	struct pm_slot *s = slot_of(me);
	switch (me->class_id) {
	case PM_CLS_ETH_PMHD:   rc = omci_api_ethernet_pmhd_thr_set(ctx, id, thr); break;            /*@ @0x413934 */
	case PM_CLS_ETH_PMHD2:  rc = omci_api_ethernet_pmhd2_thr_set(ctx, id, thr[0]); break;        /*@ @0x41493c */
	case PM_CLS_ETH_PMHD3:  rc = omci_api_ethernet_pmhd3_thr_set(ctx, id, thr); break;           /*@ @0x414bac */
	case PM_CLS_EFR_US:     rc = omci_api_ethernet_us_pmhd_thr_set(ctx, id, thr); break;         /*@ @0x414fa4 */
	case PM_CLS_BRIDGE_PMHD: rc = omci_api_mac_bridge_pmhd_thr_set(ctx, id, thr[0]); break;      /*@ @0x419884 */
	case PM_CLS_GAL_PMHD:   rc = omci_api_gal_ethernet_pmhd_thr_set(ctx, id, thr[0]); break;     /*@ @0x416cbc */
	case PM_CLS_FEC_PMHD:   rc = omci_api_fec_pmhd_thr_set(ctx, id, thr); break;                 /*@ @0x4169cc */
	case PM_CLS_GEM_PMHD:   /*@ @0x417f44: (0, thr[2], thr[3], thr[4], thr[0]) */
		rc = fetch_gpix(ctx, mib, id, &gpix);
		if (rc == 0)
			rc = omci_api_gem_port_pmhd_thr_set(ctx, gpix, 0, thr[2], thr[3], thr[4], thr[0]);
		break;
	case PM_CLS_CTP_PMHD:   /*@ @0x417cbc: (thr[0], thr[1], thr[2], thr[3], 0) */
		rc = fetch_gpix(ctx, mib, id, &gpix);
		if (rc == 0)
			rc = omci_api_gem_port_pmhd_thr_set(ctx, gpix, thr[0], thr[1], thr[2], thr[3], 0);
		break;
	case PM_CLS_EXT_PMHD:
	case PM_CLS_EXT_PMHD64:
	case PM_CLS_IPHOST_MON:
		if (s)
			memcpy(s->thr, thr, sizeof s->thr);
		break;
	default:   /* 52, 321 (EXTERNAL + default_me_thr_set: dropped), 343 (stub) */
		break;
	}
	return rc != 0 ? PM_ERR_DRV : 0;
}

/* read Threshold data 1/2 instance `id` into thr[] (attribute n of 273 -> thr[n-1], of 274 -> thr[6+n]); a missing one
 * leaves its seven words as `absent`. */
static void thr_collect(struct mib *mib, u16 id, u32 thr[PM_THR_NUM], u32 absent1, u32 absent2)
{
	const struct me *t1 = mib_me_find(mib, PM_CLS_THR1, id), *t2 = mib_me_find(mib, PM_CLS_THR2, id);
	for (u32 i = 0; i < 7u; i++) {
		thr[i] = t1 ? get_be32(t1->data + 4 * i) : absent1;
		thr[7 + i] = t2 ? get_be32(t2->data + 4 * i) : absent2;
	}
	thr[14] = 0;
}

/*@ pm_me_thr_set (DATA: @0x40fbec, run by the Set helper @0x42a02c when attribute 2 is set, and by me_data_write @0x40b14e for
 * the classes whose init is default_me_init): thr[15] = 0; Threshold data 1 -> thr[0..6]; Threshold data 2 -> thr[8..14];
 * the class thr_set.
 * OMCID-FIX(thr2 index): stock2 stores Threshold data 2's seven values at thr[8..14] (`sw ..,64(sp)` .. 88(sp) @0x40fcc0 with
 * thr at sp+32) — one word late: thr[7] (threshold value 8) is always 0 and value 14 is past the 14 words ME 24 hands the
 * driver, so Ethernet PMHD thresholds 8..14 land on the wrong counters. Its own Threshold-data update @0x423c68 and
 * default_me_update @0x42ab70 both use thr[7..13]; ours does too.
 * OMCID-FIX(pm thr id): stock2 reads the threshold-data id from pm->ctrl_block (@0x40fc0c), which only 334/425's update ever
 * writes (pm_me_ctrl_block_set's two callers @0x413e26/@0x414306) — for every other PM class it stays 0 from the alloc
 * (@0x40f9d0), so those MEs always use Threshold data instance 0 whatever attribute 2 says. Ours reads attribute 2. */
static void pm_thr_apply(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u32 thr[PM_THR_NUM];
	thr_collect(mib, thr_id(me), thr, 0u, 0u);
	(void)class_thr_set(ctx, mib, me, thr);
}

/*@ default_me_update (DATA: @0x42ab70, the update slot +0x60c of every PM class but 334 / 425): for a PM ME (0x40fe60) the
 * threshold-data id (0x40fb58 - the same id pm_me_thr_set reads, so OMCID-FIX(pm thr id) applies), Threshold data 1 of it
 * -> thr[0..6] (@0x42abc4-0x42ac98), Threshold data 2 -> thr[7..13] (@0x42acae-0x42ad86) or, absent, 0xFFFFFFFF each
 * (@0x42ad8e-0x42ad9e); the class thr_set (+0x61c @0x42ada2) with them; its error returned.
 * OMCID-FIX(pm update thr uninit): an ABSENT Threshold data 1 leaves stock2's thr[0..6] (and thr[14] always) as uninitialised
 * stack words that reach the driver (r605 k241: BRIDGE_COUNTER_THRESHOLD_SET word 2 = 0x004a50a0, a stack address); ours
 * sends 0 there, as pm_me_thr_set does for a missing Threshold data. */
static void pm_default_update_thr(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u32 thr[PM_THR_NUM];
	thr_collect(mib, thr_id(me), thr, 0u, 0xFFFFFFFFu);
	(void)class_thr_set(ctx, mib, me, thr);
}

/*@ a Threshold data 1/2 instance changed (DATA: 273 me_update @0x423c68 / 274 @0x423f1c -> pm_thr_update @0x423c10 -> walker
 * @0x423ae0): every PM ME whose threshold id == this instance gets its class thr_set with the new values. Stock2 fills the
 * missing sibling's words with 0xFFFFFFFF here (@0x423e1c) but with 0 in pm_me_thr_set; ours uses 0 in both (one value per
 * absent sibling — INFERENCE; the two stock paths disagree) and leaves thr[14] 0 (stock2: uninitialised stack). */
static const struct me_class *const *pm_classes_list(u32 *n);
static void thr_update_walk(struct omci_ctx *ctx, struct mib *mib, u16 inst)
{
	u32 nc, thr[PM_THR_NUM];
	const struct me_class *const *cl = pm_classes_list(&nc);
	thr_collect(mib, inst, thr, 0u, 0u);
	for (u32 c = 0; c < nc; c++) {
		if (is_thr(cl[c]->class_id))
			continue;
		for (struct me *m = mib_me_next(mib, cl[c]->class_id, NULL); m; m = mib_me_next(mib, cl[c]->class_id, m))
			if (thr_id(m) == inst)
				(void)class_thr_set(ctx, mib, m, thr);
	}
}

/*@ ============================================================== 334/425: the control block (pm_me_ctrl_block_set @0x40fcfc) */
/*@ the parent check of their me_update (@0x413dc0 / 0x4142a0): class in {11, 46, 47, 266, 281, 329} (else -14), instance
 * present (else the mib_me_find error) */
static int ext_parent_check(struct mib *mib, const u8 *ctrl)
{
	u16 pc = get_be16(ctrl + 2);
	if (pc != 11 && pc != 46 && pc != 47 && pc != 266 && pc != 281 && pc != 329)
		return PM_ERR_INVALID;
	return mib_me_find(mib, pc, get_be16(ctrl + 4)) ? 0 : PM_ERR_NOT_FOUND;
}

static void ext_ctrl_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, struct pm_slot *s, const u8 *ctrl)
{
	u16 old_dis = get_be16(s->ctrl + 8), newly;
	memcpy(s->ctrl, ctrl, 16);
	newly = (u16)(~old_dis & get_be16(s->ctrl + 8));
	/*@ TCAs whose disable bit just turned on (or the global bit) are cleared (@0x40fd78-0x40fdb8; this site shifts by the
	 * TCA number - 1, correctly; OUR bit index is the threshold number - 1, the same bit for 334/425) */
	for (u32 i = 0; i < ARRAY_LEN(tca_ext); i++)
		if (ext_disabled(newly, tca_ext[i].thr - 1u))
			(void)tca_set(ctx, s, me, tca_ext[i].tca, false);
	if (s->ctrl[6] & 0x80u) {   /*@ accumulation disable bit 16 = reset all counters (self-clearing) @0x40fdba */
		internal_sync(ctx, mib, me, s);
		for (u32 i = 0; i < ARRAY_LEN(tca_ext); i++)
			(void)tca_set(ctx, s, me, tca_ext[i].tca, false);
		set_be16(s->ctrl + 6, (u16)(get_be16(s->ctrl + 6) & 0x7fffu));
	}
}

/* =========================================================================================== the init checks
 * DATA: each class's me_init (+0x600). Returns 0, PM_ERR_NOT_FOUND (a parent missing: mib_me_find) or PM_ERR_INVALID. */
static int init_check(struct mib *mib, struct me *me)
{
	u16 id = me->instance;
	u32 v;
	int rc;
	switch (me->class_id) {
	case PM_CLS_ETH_PMHD: case PM_CLS_ETH_PMHD2: case PM_CLS_ETH_PMHD3:   /*@ @0x413c20 / 0x414a18 / 0x414e34: PPTP UNI */
		return mib_me_find(mib, 11, id) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_BRIDGE_PMHD:   /*@ @0x41995c: MAC bridge service profile */
		return mib_me_find(mib, 45, id) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_BP_PMHD:       /*@ @0x41b240 */
		return mib_me_find(mib, 47, id) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_GEM_PMHD: case PM_CLS_CTP_PMHD:   /*@ @0x4180c0 / 0x417dd0: the GEM port network CTP */
		return mib_me_find(mib, 268, id) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_GAL_PMHD:      /*@ @0x416d98: the GEM interworking TP */
		return mib_me_find(mib, 266, id) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_FEC_PMHD:      /*@ @0x416b20: ANI-G */
		return mib_me_find(mib, 263, id) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_IPHOST_MON:    /*@ @0x419138: IP host config data */
		return mib_me_find(mib, 134, id) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_EFR_DS: case PM_CLS_EFR_US:   /*@ @0x413768 / 0x415268: ME 47, TP type 1, the PPTP UNI it points at */
		rc = me_attr_u(mib, 47, id, 3, &v);
		if (rc != 0)
			return rc;
		if (v != 1u)
			return PM_ERR_INVALID;
		rc = me_attr_u(mib, 47, id, 4, &v);
		if (rc != 0)
			return rc;
		return mib_me_find(mib, 11, (u16)v) ? 0 : PM_ERR_NOT_FOUND;
	case PM_CLS_EXT_PMHD: case PM_CLS_EXT_PMHD64:   /*@ init @0x413e64 -> me_data_write -> update @0x413dc0 (attr 2 in sbc) */
		return ext_parent_check(mib, me->data + 1);
	default:   /*@ 343 (@0x427354: nothing), 273/274 (default_me_init) */
		return 0;
	}
}

/* the class shutdown (+0x604): 24, 267, 321, 322 reset the driver counters; the others do nothing. A failure is reported by
 * stock2 (-13) but the ME goes anyway. */
static void class_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u32 gpix;
	switch (me->class_id) {
	case PM_CLS_ETH_PMHD: (void)omci_api_ethernet_pmhd_cnt_reset(ctx, me->instance); break;     /*@ @0x413be4 */
	case PM_CLS_EFR_DS:   (void)omci_api_ethernet_ds_pmhd_cnt_reset(ctx, me->instance); break;  /*@ @0x41372c */
	case PM_CLS_EFR_US:   (void)omci_api_ethernet_us_pmhd_cnt_reset(ctx, me->instance); break;  /*@ @0x41522c */
	case PM_CLS_GEM_PMHD:   /*@ @0x418084: cnt_reset 0x43ba40 runs whether or not the CTP is there (a failed Create's
				 * shutdown included — the differential fuzzer's Create_267_0xb36d: stock2 the GTC + GEM resets) */
		if (fetch_gpix(ctx, mib, me->instance, &gpix) != 0)
			gpix = OMCID_PM_GPIX_NONE;
		(void)omci_api_gem_port_pmhd_cnt_reset(ctx, gpix);
		break;
	default:
		break;
	}
}

/* ================================================================================================ handlers */
/*@ Create (action 4). DATA shape: generic create @0x42a850 -> mib_me_create @0x40be20: pm context alloc, me_init (a failure
 * runs me_shutdown and the create fails: ME_NOT_FOUND -> parameter error 3, anything else -> processing error 1 — 4.5.0
 * create_action_handle l.866-880), pm_me_add, the pm_me_sync STUB @0x40fb54 (returns 0). Response: result + exec mask. */
static enum omci_result pm_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct pm_slot *s;
	int rc;
	dp_sbc_parse(me->cls, req, me->data);
	rc = init_check(mib, me);
	if (rc == 0 && !is_thr(me->class_id) && !(s = slot_new(me)))
		rc = -4;   /* OMCI_ERROR_MEMORY -> device busy */
	if (rc != 0) {
		enum omci_result r = rc == PM_ERR_NOT_FOUND ? OMCI_MR_PARAM_ERR : rc == -4 ? OMCI_MR_DEVICE_BUSY : OMCI_MR_PROC_ERR;
		(void)mib_me_delete(mib, me->class_id, me->instance);
		dp_create_rsp(rsp, r, 0);
		return r;
	}
	if (is_thr(me->class_id)) {
		thr_update_walk(ctx, mib, me->instance);   /* default_me_init -> me_data_write -> 273/274 update */
	} else {
		s = slot_of(me);
		if (is_ext(me->class_id))
			ext_ctrl_set(ctx, mib, me, s, me->data + 1);
		/*@ OMCID-FIX(pm baseline at create): stock2's create calls the pm_me_sync STUB @0x40fb54 (`jr ra; li v0,0`) where
		 * a counters sync @0x40fae8 exists, so an INTERNAL ME's ABS snapshot starts at 0 and its first 1-s poll adds the
		 * driver's whole lifetime total into the creation interval. Ours takes the baseline. */
		if (is_internal(me->class_id))
			internal_sync(ctx, mib, me, s);
		/*@ 51 / 135: their init is default_me_init (0x42ade0, @0x41999a / 0x419138) -> me_data_write, whose class update is
		 * default_me_update 0x42ab70 - a class thr_set of its own - BEFORE pm_me_thr_set (#375 2026-10-14: r605 k241, stock2
		 * two BRIDGE_COUNTER_THRESHOLD GET/SET pairs, ours one) */
		if (me->class_id == PM_CLS_BRIDGE_PMHD || me->class_id == PM_CLS_IPHOST_MON)
			pm_default_update_thr(ctx, mib, me);
		/*@ OMCID-FIX(pm thr at create): stock2 applies the thresholds at create only for 51/135/334/425 (their init runs
		 * default_me_init -> me_data_write -> pm_me_thr_set); 24/89/296/312/321/322/341/343/267/276/52 get them only on a
		 * later Set of attribute 2 or a Threshold-data update. Ours applies them at create for every PM class. */
		pm_thr_apply(ctx, mib, me);
	}
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/*@ every PM class's shutdown hook: the class shutdown (+0x604, above) and the PM context freed (stock2 mib_me_delete
 * 0x40c1f6 -> 0x40fa7c, just before the shutdown). A Delete (the generic 0x42a928), a failed init (pm_create), a MIB reset
 * and the SIGTERM shutdown all reach it through mib_me_delete (#375, 2026-10-14: a MIB reset reset no counters before). */
static void pm_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	class_shutdown(ctx, mib, me);
	slot_free(me);
}

/*@ Set (action 8). DATA shape: set helper @0x429e24 — stage; nothing changed -> 0 at once (0x429f3a); the class update
 * (334/425: the parent check + control block; every other PM class: default_me_update 0x42ab70, its own thr_set —
 * pm_default_update_thr), then pm_me_thr_set when attribute 2 is in the mask (BEFORE the update result is looked at,
 * @0x42a02c), then an update failure answers parameter error with the mask as the execution mask and keeps the old data.
 * Response: result, optional-attr mask (0), execution mask (dp_set's shape). Threshold data 1/2: store, then the
 * threshold walk. */
static enum omci_result pm_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			       const struct omci_msg *req, struct omci_rsp *rsp)
{
	u8 stage[OMCID_ME_DATA_MAX];
	u16 mask, exec = 0;
	enum omci_result r = OMCI_MR_OK;
	struct pm_slot *s = slot_of(me);
	/* the shared front of stock2's Set (omcid_me_base.c): length, permissions (9), the fetch (short -> 1) */
	if (!omcid_set_front(mib, me, req, rsp, &mask, stage, &r))
		return r;
	/* nothing changed -> result 0 with no update and no pm_me_thr_set (the Set core returns at 0x429f3a, before both:
	 * is_data_updated 0x40af44; dp_set's rule) */
	if (omcid_me_changed(me, stage, mask) == 0)
		goto out;
	/*@ the class's validate (record +0x608, the Set core @0x429f62-0x429fca: rc -> 1; a requested attribute flagged -> 3
	 * with those and opt = ~exec & the not-supported mask) — pm_set ran none before 2026-10-14 */
	if (omcid_class_validate(me->cls)) {
		u16 v = 0;
		if (omcid_class_validate(me->cls)(mib, me, stage, &v) != OMCI_MR_OK) {
			r = OMCI_MR_PROC_ERR;
			goto out;
		}
		if (v & mask) {
			omcid_set_rsp(rsp, OMCI_MR_PARAM_ERR, (u16)(~v & omcid_me_nsup_mask(mib, me->cls)), (u16)(v & mask));
			return OMCI_MR_PARAM_ERR;
		}
	}
	if (is_thr(me->class_id)) {
		memcpy(me->data, stage, sizeof stage);
		thr_update_walk(ctx, mib, me->instance);
	} else if (is_ext(me->class_id) && (mask & 0x4000u)) {
		int rc = ext_parent_check(mib, stage + 1);
		if (rc == 0) {
			memcpy(me->data, stage, sizeof stage);
			if (s)
				ext_ctrl_set(ctx, mib, me, s, me->data + 1);
		}
		pm_thr_apply(ctx, mib, me);   /* before the update result is checked (on failure: the old id) */
		if (rc != 0) {
			r = OMCI_MR_PARAM_ERR;
			exec = mask;
		}
	} else {
		memcpy(me->data, stage, sizeof stage);
		pm_default_update_thr(ctx, mib, me);   /* the class update = default_me_update 0x42ab70: its own thr_set */
		if (mask & 0x4000u)
			pm_thr_apply(ctx, mib, me);
	}
out:
	omci_rsp_put_u8(rsp, (u8)r);
	omci_rsp_put_be16(rsp, 0);
	omci_rsp_put_be16(rsp, exec);
	if (r == OMCI_MR_OK)
		mib_data_sync_bump(mib);
	return r;
}

/*@ the interval refresh a Get runs first (DATA: me_data_read @0x40ab28 -> pm_interval_update @0x40f6b0 -> pm_me_counters_get):
 * EXTERNAL: counters_get(curr) into me->data; INTERNAL: counters_get(ABS) + accumulate + TCA check. */
static int pm_refresh(struct omci_ctx *ctx, struct mib *mib, struct me *me, bool curr)
{
	struct pm_slot *s;
	if (is_thr(me->class_id))
		return 0;
	s = slot_of(me);
	if (!s)
		return PM_ERR_DRV;
	if (is_internal(me->class_id))
		return internal_update(ctx, mib, me, s);
	return counters_fetch(ctx, mib, me, curr, me->data, s);
}

/*@ Get (9) and Get-current-data (28). DATA shape: get_action_handle @0x42a44c + get_handle_helper @0x429aec — the pre-check
 * over EVERY requested attribute first (one the class lacks or the OMCC version gates: invalid; not supported / not
 * readable: flagged), then one WHOLE-ME read per requested attribute that fits the 25 baseline value bytes (1959 extended),
 * each re-running the refresh (me_data_read -> pm_interval_update -> the counters get: the live end state's Get 341 mask
 * 0xbc00, stock2 five GTC + GEM counter pairs, ours one until 2026-10-15); a failed read fails ITS attribute; the first
 * attribute past the budget ends the walk unreported. Any execution bit -> result 9 with
 * attribute mask 0; a lacking attribute among them (the class's invalid-attribute mask: stock2 1 with every mask 0) is
 * answered by the stock ONT's rule (omcid_me_base.c omcid_get_result, TASKS #686).
 * Attribute 1 is the volatile interval end time (pm_interval_end_time_get @0x40f644: 0 in continuous mode); 334/425's
 * attribute 2 reads the PM control block (get handler @0x40fb58). Baseline: result, mask, values, opt mask @28, exec @30;
 * extended: result, mask, opt, exec, values. */
static enum omci_result pm_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			       const struct omci_msg *req, struct omci_rsp *rsp)
{
	u8 vals[OMCI_EXT_CONTENT_MAX], src[OMCID_ME_DATA_MAX];
	u32 nv = 0, used = 0, max = req->extended ? 1959u : OMCI_BASELINE_GET_VALUES_MAX;
	u16 mask, amask = 0, exec = 0, failed = 0, undef = 0, opt, valid;
	bool curr = req->action == OMCI_ACT_GET_CURRENT;
	struct pm_slot *s;
	u8 result;
	if (req->content_len < 2) {
		/*@ the generic Get 0x42a44c (Get current data 0x42a814 calls it): an extended request under 2 content bytes ->
		 * result 1, length 1 (@0x42a5bc-0x42a5d4) */
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PROC_ERR);
		return OMCI_MR_PROC_ERR;
	}
	mask = get_be16(req->content);
	valid = mib ? omcid_me_valid_mask(mib, me->cls) : 0xFFFFu;
	for (u8 n = 1; n <= 16; n++) {       /* the pre-check 0x429630 */
		u16 bit = (u16)(0x8000u >> (n - 1));
		const struct me_attr *a;
		if (!(mask & bit))
			continue;
		a = attr_of(me->cls, n);
		if (!a || !(valid & bit)) {
			undef |= bit;            /* answered by the stock ONT's rule (omcid_get_result) */ /*@ TASKS #686 */
		} else {
			struct omcid_attr_shown sh;   /* what the OLT is shown */ /*@ W1342; TASKS #782 */
			omcid_attr_shown(mib, me->cls, n, &sh);
			if (!sh.defined || !sh.readable)
				exec |= bit;
		}
	}
	for (u8 n = 1; n <= 16; n++) {       /* get_handle_helper: one refresh per requested attribute that fits */
		u16 bit = (u16)(0x8000u >> (n - 1));
		const struct me_attr *a;
		if (!(mask & bit))
			continue;
		a = attr_of(me->cls, n);       /*@ one the class lacks: size 0, still read (stock2's Get 341 attr 7, DATA 2026-10-15) */
		if (a && used + a->size > max)
			break;
		if (pm_refresh(ctx, mib, me, curr) != 0)
			failed |= bit;
		else
			used += a ? a->size : 0u;
	}
	s = slot_of(me);
	memcpy(src, (s && is_internal(me->class_id) && !curr) ? s->hist : me->data, sizeof src);
	if (s) {
		src[0] = fifteen_min(s) ? pm.iet : 0u;
		if (is_ext(me->class_id))
			memcpy(src + 1, s->ctrl, 16);
	}
	for (u8 n = 1; n <= 16; n++) {
		u16 bit = (u16)(0x8000u >> (n - 1));
		const struct me_attr *a;
		if (!(mask & bit))
			continue;
		a = attr_of(me->cls, n);
		if (!a)
			continue;                   /* flagged by the pre-check */
		if (omcid_persona_slot(OMCID_POL_GET_UNDEFINED) == OMCID_GU_9_MASKS && ((undef | exec) & bit))
			continue;                   /* MecMgr's walk takes only the valid attributes (omcid_get_result) */ /*@ W1293 */
		if (nv + a->size > max)
			break;
		if (failed & bit) {
			exec |= bit;
			continue;
		}
		memcpy(vals + nv, src + a->offset, a->size);
		nv += a->size;
		amask |= bit;
	}
	result = omcid_get_result(mask, undef, exec, &amask, &opt, &exec);
	omci_rsp_put_u8(rsp, result);
	omci_rsp_put_be16(rsp, amask);
	if (req->extended) {
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
		omci_rsp_put_bytes(rsp, vals, nv);
	} else {
		u8 pad[OMCI_BASELINE_GET_VALUES_MAX];
		omci_rsp_put_bytes(rsp, vals, nv);
		memset(pad, 0, sizeof pad);
		omci_rsp_put_bytes(rsp, pad, OMCI_BASELINE_GET_VALUES_MAX - nv);
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
	}
	return (enum omci_result)result;
}

/* ============================================================================= interval end / tick / sync time */
static void walk_pm(struct omci_ctx *ctx, struct mib *mib, void (*fn)(struct omci_ctx *, struct mib *, struct me *))
{
	u32 nc;
	const struct me_class *const *cl = pm_classes_list(&nc);
	for (u32 c = 0; c < nc; c++) {
		if (is_thr(cl[c]->class_id))
			continue;
		for (struct me *m = mib_me_next(mib, cl[c]->class_id, NULL); m; m = mib_me_next(mib, cl[c]->class_id, m))
			fn(ctx, mib, m);
	}
}

/*@ interval_end_walker (DATA: @0x40f590): a PM ME in 15-min mode; INTERNAL: counters_get(END) (accumulate + TCA check),
 * CURR -> HIST, the new CURR zeroed except its header (334/425: 17 bytes = interval end time + control block; else 3); then
 * a non-empty TCA bitmap is sent whole and, when that succeeded, cleared. */
static void interval_end_one(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct pm_slot *s = slot_of(me);
	if (!s || !fifteen_min(s))
		return;
	if (is_internal(me->class_id)) {
		u32 hdr = is_ext(me->class_id) ? 17u : 3u;
		(void)internal_update(ctx, mib, me, s);
		memcpy(s->hist, me->data, sizeof s->hist);
		memset(me->data + hdr, 0, me->cls->data_size - hdr);
	}
	if (!bitmap_empty(s->tca) && tca_send(ctx, me, s->tca) == 0)
		memset(s->tca, 0, sizeof s->tca);
}

/*@ (stock2 pm_interval_end @0x40f810: on a failed walk it prints "/opt/lantiq/bin/omci_sync_time.sh" as the error FORMAT,
 * pool word @0x40f898 — a print, never an exec; omcid_me_equip.c omcid_onu_g_sync_time has the evidence) */
void omcid_pm_interval_end_event(struct omci_ctx *ctx, struct mib *mib)
{
	u8 iet = pm.ev_cnt;   /*@ event.interval_end_time = the api counter, then the counter++ (@0x434014-0x43401e) */
	pm.ev_cnt++;
	(void)omcid_pm_interval_end(ctx, mib, iet);
}

/*@ pm_interval_end @0x40f810 itself (the event's arm above and the command pipe's `ie` 0x405b40 -> 0x407f7c): the interval
 * end time := the argument (`sb s1,1936(s0)` @0x40f848), then the walk under the MIB lock; returns 0 (a failed walk is
 * only printed) — coverage wave S1, 2026-10-15 */
int omcid_pm_interval_end(struct omci_ctx *ctx, struct mib *mib, u8 interval_end_time)
{
	pm.iet = interval_end_time;
	if (!mib)
		return 0;
	mib_lock(mib);
	walk_pm(ctx, mib, interval_end_one);
	mib_unlock(mib);
	return 0;
}

static void tick_one(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct pm_slot *s = slot_of(me);
	if (s && is_internal(me->class_id))
		(void)internal_update(ctx, mib, me, s);   /* "PmThread - Managed Entity counters update error" is only logged */
}

void omcid_pm_tick(struct omci_ctx *ctx, struct mib *mib, u32 elapsed_ms)
{
	if (mib) {
		mib_lock(mib);
		/* stock2 walks its PM list (creation order); OURS walks the MIB class by class — the same MEs, an order only the
		 * TCA frames of one tick could show (INFERENCE) */
		walk_pm(ctx, mib, tick_one);
		mib_unlock(mib);
	}
	pm.acc_ms += elapsed_ms;
	if (pm.acc_ms > 899999u) {   /*@ `lw v1,0xdbb9f; slt v1,v0` @0x40f508 */
		pm.iet++;
		pm.acc_ms = 0;
	}
}

static void sync_one(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct pm_slot *s = slot_of(me);
	(void)ctx; (void)mib;
	if (s)
		memset(s->tca, 0, sizeof s->tca);
}

void omcid_pm_sync_reset(struct omci_ctx *ctx, struct mib *mib)
{
	pm.iet = 0;
	pm.acc_ms = 0;
	if (mib)
		walk_pm(ctx, mib, sync_one);
	pm.ev_cnt = 0;   /*@ omci_api_sync_time @0x43346c: `sb v1,15050(a0)` with v1 = 0 — api ctx+15050 IS this counter */
}

int omcid_pm_sync_time(struct omci_ctx *ctx, struct mib *mib)
{
	if (mib)
		mib_lock(mib);
	omcid_pm_sync_reset(ctx, mib);
	if (mib)
		mib_unlock(mib);
	return omci_api_sync_time(ctx);
}

/* ============================================================================================== the classes */
#define PM_ACTIONS(get) { \
	[OMCI_ACT_CREATE] = pm_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = pm_set, \
	[OMCI_ACT_GET] = get, [OMCI_ACT_GET_CURRENT] = get }
#define PM_CLASS(var, id, nm, at, dsz) \
	static const struct me_class var = { .class_id = (id), .name = (nm), .attrs = (at), \
		.nattr = (u8)ARRAY_LEN(at), .data_size = (dsz), .sbc_mask = 0x4000u, .shutdown_ex = pm_shutdown, \
		.actions = PM_ACTIONS(pm_get) }
PM_CLASS(me_eth_pmhd, PM_CLS_ETH_PMHD, "Ethernet PMHD", eth_pmhd_attrs, 59);
PM_CLASS(me_bridge_pmhd, PM_CLS_BRIDGE_PMHD, "Bridge PMHD", bridge_pmhd_attrs, 7);
PM_CLASS(me_bp_pmhd, PM_CLS_BP_PMHD, "Bridge port PMHD", bp_pmhd_attrs, 23);
PM_CLASS(me_eth_pmhd2, PM_CLS_ETH_PMHD2, "Ethernet PMHD 2", eth_pmhd2_attrs, 7);
PM_CLASS(me_iphost_mon, PM_CLS_IPHOST_MON, "IP host monitoring data", iphost_mon_attrs, 19);
PM_CLASS(me_gem_pmhd, PM_CLS_GEM_PMHD, "GEM port PMHD", gem_pmhd_attrs, 30);
PM_CLASS(me_gal_pmhd, PM_CLS_GAL_PMHD, "GAL Ethernet PMHD", gal_pmhd_attrs, 7);
PM_CLASS(me_eth_pmhd3, PM_CLS_ETH_PMHD3, "Ethernet PMHD 3", eth_pmhd3_attrs, 59);
PM_CLASS(me_fec_pmhd, PM_CLS_FEC_PMHD, "FEC PMHD", fec_pmhd_attrs, 21);
PM_CLASS(me_efr_ds, PM_CLS_EFR_DS, "Ethernet frame PMHD DS", efr_ds_attrs, 59);
PM_CLASS(me_efr_us, PM_CLS_EFR_US, "Ethernet frame PMHD US", efr_us_attrs, 59);
PM_CLASS(me_ext_pmhd, PM_CLS_EXT_PMHD, "Ethernet Extended PMHD", ext_pmhd_attrs, 73);
PM_CLASS(me_ctp_pmhd, PM_CLS_CTP_PMHD, "GEM port network CTP PMHD", ctp_pmhd_attrs, 31);
PM_CLASS(me_energy_pmhd, PM_CLS_ENERGY_PMHD, "Energy consumption PMHD", energy_pmhd_attrs, 15);
PM_CLASS(me_ext_pmhd64, PM_CLS_EXT_PMHD64, "Ethernet Extended PMHD 64", ext_pmhd64_attrs, 129);
/* Threshold data 1/2: actions 4, 6, 8, 9 (no Get-current-data; record +0x588); every attribute set-by-create */
static const struct me_class me_thr1 = { .class_id = PM_CLS_THR1, .name = "Threshold data 1", .attrs = thr1_attrs,
	.nattr = (u8)ARRAY_LEN(thr1_attrs), .data_size = 28, .sbc_mask = 0xfe00u, .shutdown_ex = pm_shutdown,
	.actions = { [OMCI_ACT_CREATE] = pm_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = pm_set,
		     [OMCI_ACT_GET] = pm_get } };
static const struct me_class me_thr2 = { .class_id = PM_CLS_THR2, .name = "Threshold data 2", .attrs = thr2_attrs,
	.nattr = (u8)ARRAY_LEN(thr2_attrs), .data_size = 28, .sbc_mask = 0xfe00u, .shutdown_ex = pm_shutdown,
	.actions = { [OMCI_ACT_CREATE] = pm_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = pm_set,
		     [OMCI_ACT_GET] = pm_get } };

/* a persona's PM class (the library loader, omcid_library.c `pm`) takes every PM class's actions and shutdown */ /*@ W1297 */
void omcid_pm_persona_class(struct me_class *cls)
{
	static const struct me_class pm_like = { .actions = PM_ACTIONS(pm_get) };
	for (u32 a = 0; a < OMCI_ACTIONS_NUM; a++)
		if (pm_like.actions[a])
			cls->actions[a] = pm_like.actions[a];
	cls->shutdown_ex = pm_shutdown;
}

static const struct me_class *const pm_classes[] = {
	&me_eth_pmhd, &me_bridge_pmhd, &me_bp_pmhd, &me_eth_pmhd2, &me_iphost_mon, &me_gem_pmhd, &me_thr1, &me_thr2,
	&me_gal_pmhd, &me_eth_pmhd3, &me_fec_pmhd, &me_efr_ds, &me_efr_us, &me_ext_pmhd, &me_ctp_pmhd, &me_energy_pmhd,
	&me_ext_pmhd64,
};

static const struct me_class *const *pm_classes_list(u32 *n)
{
	*n = (u32)ARRAY_LEN(pm_classes);
	return pm_classes;
}

/* MIB build (ctx NULL): everything back to zero but the hooks (wired once by the daemon); MIB-Reset: the per-ME contexts go
 * with their MEs, the interval counters stay (stock2 keeps them in ctx->pm and the api ctx) */
static void pm_reset(struct omci_ctx *ctx)
{
	for (u32 i = 0; i < pm.nslot; i++)
		slot_at(i)->used = false;
	pm.nslot = 0;
	omcid_pool_release(&pm_slots);   /* the grown contexts given back (every PM ME is gone) */ /*@ W874 */
	if (!ctx) {
		pm.iet = 0;
		pm.acc_ms = 0;
		pm.ev_cnt = 0;
	}
}

static const struct omcid_group pm_group = {
	"pm", pm_classes, (u32)ARRAY_LEN(pm_classes), NULL, 0, pm_reset
};
OMCID_GROUP(pm_group);
