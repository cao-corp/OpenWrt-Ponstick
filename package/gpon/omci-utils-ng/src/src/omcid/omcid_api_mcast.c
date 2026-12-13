/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_api_mcast.c — the multicast group's omci_api layer (PURE tier, host + mips) — TASKS #375.
 *
 * Every driver access goes through omci_api_issue (ctx->dev_issue). D6: each body was re-derived from STOCK2's shipped omcid
 * (md5 5a40144b, MIPS16e, base 0x400000; port_scoping/scripts/mips16_dis.py) — the stock2 VA is cited at each function — and
 * compared with the 4.5.0 source (external_repos/MrLenin_8311-lantiq-firmware/omcid/gpon_omci_api-4.5.0/src/me/
 * omci_api_multicast_*.c). Each says CONFIRMED (stock2 == 4.5.0), CORRECTED (stock2 differs; stock2 followed) or carries an
 * OMCID-FIX (a stock2 defect NOT copied).
 *
 * Endianness: the ext-VLAN buffer is the VLAN group's model — native u32 words holding the big-endian bitfield VALUE — so a
 * byte stock2 stores at offset k of the 1044-B buffer is written here as byte (k % 4) of word k / 4 counted from the MSB.
 */
#include "omcid_mcast.h"
#include "omcid_vlan.h"
#include "omcid_qos.h"
#include "base/base.h"
#include <string.h>

/*@ ================================================================================================= map 22 ==
 * stock2's mapper type 22: multicast GEM IWTP (281) id -> its GEM port network CTP (268) id (DATA: explicit_map in
 * omci_api_multicast_gem_interworking_tp_update @0x43dc90; read by the VLAN group's association type 6 @0x438da8 and the bridge
 * group's TP type 6 @0x43ca78). File-static, emptied by omci_api_mcast_reset (the group's reset hook). */
/*@ W874: map 22's pairs are explicit (both keys free — map22_explicit) and each names a GEM port network CTP (the ME 281's attribute
 * 1 must name an existing ME 268, mgi_validate), so it holds at most one pair per CTP; a CTP exists only while its GEM port
 * does (omci_api_gem_port_network_ctp_update: GEM_PORT_ADD, gpix < 256 on the 7.5.1 driver) — 256 (DATA, as OMCID_MAP_CAP).
 * stock2's mapper has no count limit (a malloc per pair). Until W874 it was 32: the 33rd multicast GEM IWTP failed its Create.
 * OMCID-FIX(map pairs 256) */
#define MAP22_CAP 256u
static struct { u32 n; u16 id[MAP22_CAP]; u16 ctp[MAP22_CAP]; } map22;

int omci_mcast_map22_get(u16 mc_iwtp_me_id, u32 *ctp_me_id)
{
	for (u32 i = 0; i < map22.n; i++)
		if (map22.id[i] == mc_iwtp_me_id) {
			*ctp_me_id = map22.ctp[i];
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_NOT_FOUND;
}

static int map22_explicit(u16 id, u16 ctp)
{
	for (u32 i = 0; i < map22.n; i++)
		if (map22.id[i] == id || map22.ctp[i] == ctp)
			return OMCI_API_ERROR;   /* 4.5.0 explicit_map: both keys must be free */
	if (map22.n >= MAP22_CAP)
		return OMCI_API_ERROR;
	map22.id[map22.n] = id;
	map22.ctp[map22.n] = ctp;
	map22.n++;
	return OMCI_API_SUCCESS;
}

static int map22_remove(u16 id)
{
	for (u32 i = 0; i < map22.n; i++)
		if (map22.id[i] == id) {
			map22.n--;
			map22.id[i] = map22.id[map22.n];
			map22.ctp[i] = map22.ctp[map22.n];
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_NOT_FOUND;
}

/* the ANI exception meter's state (DATA: api ctx+15160 available, +15164 meter index (u16 read @+15166), +15168 rate) */
static struct { bool avail; u32 idx; u32 rate; } exc_meter;

void omci_api_mcast_reset(void)
{
	memset(&map22, 0, sizeof map22);
	memset(&exc_meter, 0, sizeof exc_meter);
}

/* ===================================================================== 281 Multicast GEM interworking TP ======== */
/*@ CORRECTED vs 4.5.0 (stock2 @0x43dc90): 7.5.1 keeps ONLY the map-22 binding (4.5.0 also programmed the GEM port's MC flag
 * here; 7.5.1 moved that to the bridge port's TP type 6 leg @0x43cb64). A mapped id answers 0 with nothing changed; else the
 * id is pinned to ctp_ptr (explicit_map, its error returned).
 * OMCID-FIX(mc iwtp ctp remap) — a stock2 defect NOT copied: a Set of attribute 1 on a mapped ME leaves map 22 on the OLD CTP
 *   (stock's index_get hit returns before any remap), so the bridge port and the ext-VLAN association keep resolving the old
 *   GEM port. Ours re-pins the id when the CTP changed. (A DEVIATIONS §G row is due when our omcid ships.) */
int omci_api_multicast_gem_interworking_tp_update(struct omci_ctx *ctx, u16 me_id, u16 ctp_ptr)
{
	u32 cur;
	(void)ctx;
	if (omci_mcast_map22_get(me_id, &cur) == OMCI_API_SUCCESS) {
		if (cur == ctp_ptr)
			return OMCI_API_SUCCESS;
		(void)map22_remove(me_id);   /*@ OMCID-FIX(mc iwtp ctp remap) */
	}
	return map22_explicit(me_id, ctp_ptr);
}

/*@ CONFIRMED in shape vs 4.5.0 (stock2 @0x43dd08): a mapped id is removed (an error returned); an unmapped id -> 0. */
int omci_api_multicast_gem_interworking_tp_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 cur;
	(void)ctx;
	if (omci_mcast_map22_get(me_id, &cur) != OMCI_API_SUCCESS)
		return OMCI_API_SUCCESS;
	return map22_remove(me_id);
}

/*@ CORRECTED vs 4.5.0 (stock2 @0x43dd48 add / @0x43ddb0 remove): 7.5.1 reduced both to a debug print — no driver call; the
 * address table is enforced by the MCC (mcc_omci_mc_ipv4_table_match @0x430284). Return 0. */
int omci_api_multicast_gem_interworking_tp_mc_addr_add(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 sec_idx,
						       u32 start, u32 stop)
{
	(void)ctx; (void)me_id; (void)gem_port_id; (void)sec_idx; (void)start; (void)stop;
	return OMCI_API_SUCCESS;
}

int omci_api_multicast_gem_interworking_tp_mc_addr_remove(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 sec_idx)
{
	(void)ctx; (void)me_id; (void)gem_port_id; (void)sec_idx;
	return OMCI_API_SUCCESS;
}

/*@ 281 attribute 6 (operational state) — not in 4.5.0's shape (stock2 omci_api_gem_interworking_tp_op_state_get @0x43b378 ->
 * @0x446870): FIO_GPE_GEM_PORT_GET {GEM port id} (a failure -> state 1, return 0); then the GEM port index's DS row (table 25,
 * when the port's direction has bit 1) and US row (table 33, bit 0) — a read error -> state 1, -1; a direction the port lacks
 * counts as valid. State 0 (enabled) when both are valid, else 1. */
int omci_api_gem_interworking_tp_op_state_get(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u8 *state)
{
	struct gpe_gem_port g;
	struct gpe_table_entry e;
	u32 ds_valid = 1, us_valid = 1;
	(void)me_id;
	memset(&g, 0, sizeof g);
	g.gem_port_id = gem_port_id;
	if (omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_GET, &g, (u32)sizeof g) != 0) {
		*state = 1;
		return 0;
	}
	if (g.data_direction & 2u) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, g.gem_port_index & 0xffffu, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0) {
			*state = 1;
			return OMCI_API_ERROR;
		}
		ds_valid = gte_get(&e, DSG_VALID);
	}
	if (g.data_direction & 1u) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, g.gem_port_index & 0xffffu, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0) {
			*state = 1;
			return OMCI_API_ERROR;
		}
		us_valid = gte_get(&e, USG_VALID);
	}
	*state = (ds_valid && us_valid) ? 0 : 1;
	return 0;
}

/*@ stock2 static_acl_table_entry_add @0x43e270 / _remove @0x43e318: a debug print only in 7.5.1 (no ME handler calls them) —
 * nothing to port, so ours has neither */

/* ===================================================================== the ANI exception meter (309 / 65531) ====== */
#define EXC_METER_RATE_INIT 320000u   /*@ DATA: cir = pir = 0x4e200 @0x432f32 / @0x43213c */
#define EXC_METER_BURST     240000u   /*@ DATA: cbs = pbs = 0x3a980 @0x432f38 */
#define EXC_METER_MODE      2u        /*@ DATA: `li v0,2; sw v0,348(sp)` @0x432f3e */
#define EXC_METER_PPS_INIT  40u       /*@ DATA: `li v0,40` @0x432fd8 / @0x432156 */
#define EXC_METER_PPS_MAX   110u      /*@ DATA: `sltiu s1,111` / `li v0,110` @0x432a40-0x432a76 */
#define EXC_METER_BPS_PER_PKT 8000u   /*@ DATA: `li v0,8000` @0x432a86 */

/*@ stock2 meter get @0x445b48: GET {index} -> {cir, pir, cbs, pbs, color, mode}; -3011 -> -3, another error returned */
static int exc_meter_get(struct omci_ctx *ctx, struct gpe_meter_cfg *m)
{
	int rc;
	memset(m, 0, sizeof *m);
	m->index = exc_meter.idx & 0xffffu;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_GET, m, (u32)sizeof *m);
	if (rc == -3011)
		return -3;
	/*@ stock2's get keeps colour and mode as BYTES of its out struct (`sb` @0x445bca / @0x445bcc), so the SET built from
	 * it carries their low bytes (framework merge 2026-10-14: the words were kept whole) */
	m->color_aware &= 0xffu;
	m->mode &= 0xffu;
	return rc;
}

/*@ omci_api_start's ANI-exception step (DATA: stock2 @0x432f2e-0x432fe6; not in 4.5.0): already available -> -3 ("ANI exception
 * meter exists"); FIO_GPE_METER_CREATE; FIO_GPE_METER_CFG_SET {idx, 320000, 320000, 240000, 240000, color 0, mode 2};
 * FIO_GPE_SCE_CONSTANTS_GET, ani_exception_meter_id = idx, ani_exception_enable = 1, _SET; then available, rate 40.
 * Every failure returned with nothing recorded.
 * OMCID-FIX(exception meter create cleanup) — a stock2 defect NOT copied: a failure AFTER the meter exists (the CFG_SET, the
 *   constants' GET or SET) returns with the meter left in the driver and recorded nowhere, so the next start's adopt finds
 *   ani_exception_enable clear and creates another — one more meter per failed start (an outside review, 2026-11-29). Ours
 *   deletes the meter it made on those paths (FIO_GPE_METER_DELETE; the step's own error is the one returned). */
int omci_api_ani_exception_meter_create(struct omci_ctx *ctx)
{
	struct gpe_meter_cfg m;
	u32 sce[OMCID_SCE_CONSTANTS_WORDS], idx = 0;
	int rc;
	if (exc_meter.avail)
		return -3;
	rc = omci_api_meter_create(ctx, &idx);
	if (rc != 0)
		return rc;
	memset(&m, 0, sizeof m);
	m.index = idx;
	m.cir = m.pir = EXC_METER_RATE_INIT;
	m.cbs = m.pbs = EXC_METER_BURST;
	m.mode = EXC_METER_MODE;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_SET, &m, (u32)sizeof m);
	if (rc == 0) {
		memset(sce, 0, sizeof sce);
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sce, (u32)sizeof sce);
	}
	if (rc == 0) {
		sce[15] = idx;   /*@ gpe_sce_constants.ani_exception_meter_id @0x3c (DWARF; `sw v1,92(sp)`, struct at sp+32) */
		sce[16] = 1;     /*@ ani_exception_enable @0x40 (`sw s1,96(sp)`) */
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_SET, sce, (u32)sizeof sce);
	}
	if (rc != 0) {
		(void)omci_api_meter_delete(ctx, (u8)idx);   /*@ OMCID-FIX(exception meter create cleanup) */
		return rc;
	}
	exc_meter.avail = true;
	exc_meter.idx = idx;
	exc_meter.rate = EXC_METER_PPS_INIT;
	return 0;
}

/*@ TASKS #634 (W802) — OMCID-FIX(start adopts the exception meter): omci_api_start's step when the PON line is ALREADY enabled
 * (an in-process re-registration's build, a start that is not the boot's first). stock2's omci_api_start returns at once
 * there (@0x432c4c), so its record above stays empty for the process's life — every ME 309 / 65531 Create then answers 1
 * (rate update -3) — while the meter it created at the boot's first start still exists: mod_onu has no path that deletes it
 * (omcid deletes only the UXC meter; gpe_fwd_tables_cleanup 0x3571c touches the forwarding tables, onu_line_enable_set
 * 0x1f088 no GPE meter or SCE constant; bench r657 2026-10-18 after dozens of re-registrations: ani_exception_meter_id 66,
 * enable 1, meter 66 cir/pir 319927 cbs/pbs 240000 mode 2). Ours re-establishes the record a fresh start has, from the
 * driver: FIO_GPE_SCE_CONSTANTS_GET (its error returned); ani_exception_enable set and FIO_GPE_METER_CFG_GET of
 * ani_exception_meter_id answering 0 -> that meter is configured as the create configures it (FIO_GPE_METER_CFG_SET {id,
 * 320000, 320000, 240000, 240000, 0, 2}, its error returned) and recorded (available, rate 40); otherwise (the boot's first
 * omcid stopped before its meter step, or the meter is gone) the fresh start's create runs — never a second meter beside a
 * recorded one. */
int omci_api_ani_exception_meter_adopt(struct omci_ctx *ctx)
{
	struct gpe_meter_cfg m;
	u32 sce[OMCID_SCE_CONSTANTS_WORDS];
	int rc;
	memset(&exc_meter, 0, sizeof exc_meter);
	memset(sce, 0, sizeof sce);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sce, (u32)sizeof sce);
	if (rc != 0)
		return rc;
	if (sce[16] != 0) {
		memset(&m, 0, sizeof m);
		m.index = sce[15];
		if (omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_GET, &m, (u32)sizeof m) == 0) {
			memset(&m, 0, sizeof m);
			m.index = sce[15];
			m.cir = m.pir = EXC_METER_RATE_INIT;
			m.cbs = m.pbs = EXC_METER_BURST;
			m.mode = EXC_METER_MODE;
			rc = omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_SET, &m, (u32)sizeof m);
			if (rc != 0)
				return rc;
			exc_meter.avail = true;
			exc_meter.idx = sce[15];
			exc_meter.rate = EXC_METER_PPS_INIT;
			return 0;
		}
	}
	return omci_api_ani_exception_meter_create(ctx);
}

bool omci_api_ani_exception_meter_avail(u32 *idx)
{
	if (idx)
		*idx = exc_meter.idx;
	return exc_meter.avail;
}

/*@ the MIB-Reset step (DATA: stock2 @0x432124, called from the MIB reset @0x40c36c): not available -> nothing; meter get (a
 * failure -> nothing changed); cir = pir = 320000, the rest kept; FIO_GPE_METER_CFG_SET; on success rate = 40. */
int omci_api_ani_exception_meter_reset(struct omci_ctx *ctx)
{
	struct gpe_meter_cfg m;
	int rc;
	if (!exc_meter.avail)
		return 0;
	rc = exc_meter_get(ctx, &m);
	if (rc != 0)
		return rc;
	m.index = exc_meter.idx & 0xffffu;
	m.cir = m.pir = EXC_METER_RATE_INIT;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_SET, &m, (u32)sizeof m);
	if (rc == 0)
		exc_meter.rate = EXC_METER_PPS_INIT;
	return rc;
}

/*@ ME 309/65531 attribute 6 "Upstream IGMP rate" (DATA: stock2 @0x432a1c; not in 4.5.0): not available -> -3; meter get (its
 * error returned); a rate not above the stored one -> 0 (the meter only grows until the next MIB reset); else the stored rate
 * = min(rate, 110) packets/s, cir = pir = rate x 8000, the rest kept, FIO_GPE_METER_CFG_SET (its result returned). */
int omci_api_ani_exception_meter_rate_update(struct omci_ctx *ctx, u32 rate)
{
	struct gpe_meter_cfg m;
	int rc;
	if (!exc_meter.avail)
		return -3;
	rc = exc_meter_get(ctx, &m);
	if (rc != 0)
		return rc;
	if (!(exc_meter.rate < rate))
		return 0;
	exc_meter.rate = rate >= EXC_METER_PPS_MAX + 1u ? EXC_METER_PPS_MAX : rate;
	m.index = exc_meter.idx & 0xffffu;
	m.cir = m.pir = exc_meter.rate * EXC_METER_BPS_PER_PKT;
	return omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_SET, &m, (u32)sizeof m);
}

/* ============================================================== 310: the subscriber port's multicast ext-VLAN ====== */
/* the 1044-B ext-VLAN buffer, laid out as the VLAN group's (omcid_api_vlan.c struct gpe_ext_vlan_buf: DWARF gpe_ext_vlan) */
struct mc_ev_buf {
	u32 index;
	u32 max_vlans;
	u32 evt[2];                    /* w0 = output_tpid << 16 | input_tpid */
	u32 rule[OMCID_EXT_VLAN_RULES][2];
	u32 treat[OMCID_EXT_VLAN_RULES][2];
	u16 num_valid_rules;
	u16 pad;
};
_Static_assert(sizeof(struct mc_ev_buf) == OMCID_EXT_VLAN_BUF, "gpe_ext_vlan GET union is 1044 B");

/* byte k (0..7) of one 8-B rule / treatment, in the native-word model (byte 0 = the MSB of word 0) */
static void evb_set(u32 *w2, u32 k, u8 v)
{
	u32 sh = (3u - (k & 3u)) * 8u;
	w2[k >> 2] = (w2[k >> 2] & ~(0xffu << sh)) | ((u32)v << sh);
}

/*@ the treatment templates (DATA: stock2 .rodata — DS @0x48e0e4, 7 controls x 3 treatments x 8 B; US @0x48e18c, 3 x 3 x 8 B;
 * bytes read with rd.py). Per treatment: [0] priority (255 = the TCI's PCP), [2..3] VID (0xffff = the TCI's VID), [4] the
 * 3-bit TPID/DEI selection, [5..7] three 1-bit flags. */
static const u8 mc_ds_tpl[7][24] = {
	{ 0x0f,0,0x00,0x00,0x00,0,1,1, 0x0f,0,0x00,0x00,0x00,0,1,1, 0x0f,0,0x00,0x00,0x00,0,1,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,0,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0x09,0,0xff,0xff,0x03,0,1,1, 0x09,0,0xff,0xff,0x03,0,1,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,0,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0x09,0,0xff,0xff,0x03,0,1,1, 0x09,0,0xff,0xff,0x03,0,1,0 },
};
static const u8 mc_us_tpl[3][24] = {
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,0,1, 0xff,0,0xff,0xff,0x06,0,0,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,1, 0xff,0,0xff,0xff,0x06,0,1,0 },
	{ 0xff,0,0xff,0xff,0x06,0,1,1, 0x09,0,0xff,0xff,0x03,0,1,1, 0x09,0,0xff,0xff,0x03,0,1,0 },
};

/*@ stock2 treatment builder @0x43de10: three 8-B treatments from a 24-B template and the TCI. Out byte 3 = PCP (low nibble) |
 * VID low nibble << 4; byte 2 = VID bits 11..4; byte 1 = VID bit 12 (b0) | (t[4] & 7) << 1; byte 4 = t[5] b0 | t[6] b1 |
 * t[7] b2 | 0x80; byte 7 = 0x0f. The TCI's VID is taken & 0xfff (`li v0,4095` @0x43de1a), a template VID & 0x1fff. */
static void mc_treatments(u16 tci, const u8 *tpl, struct mc_ev_buf *b)
{
	u32 pcp = (u32)tci >> 13, vid_tci = tci & 0xfffu;
	for (u32 k = 0; k < 3; k++, tpl += 8) {
		u32 *t = b->treat[k];
		u32 prio = tpl[0] == 0xff ? (pcp & 15u) : (tpl[0] & 15u);
		u32 tv = (u32)tpl[2] << 8 | tpl[3];
		u32 vid = (tv == 0xffffu ? vid_tci : tv) & 0x1fffu;
		t[0] = t[1] = 0;
		evb_set(t, 7, 0x0f);
		evb_set(t, 3, (u8)(((vid & 15u) << 4) | prio));
		evb_set(t, 2, (u8)(vid >> 4));
		evb_set(t, 1, (u8)(((vid >> 12) & 1u) | ((tpl[4] & 7u) << 1)));
		evb_set(t, 4, (u8)((tpl[5] & 1u) | ((tpl[6] & 1u) << 1) | ((tpl[7] & 1u) << 2) | 0x80u));
	}
}

/*@ stock2 mc_ds_vlan_rules_set @0x43dee0 (ctrl < 8) / mc_us_vlan_rules_set @0x43df9c (ctrl < 4): control 0 -> 0 rules; an
 * unsupported control -> -1 ("unsupported DS/US Tag Ctrl"); else three rules (cleared, then byte 3 = 1 / 2 / 4 and byte 4 =
 * 0xa0 each) + three treatments from the control's template, 3 valid rules. */
static int mc_rules_set(bool ds, u8 ctrl, u16 tci, struct mc_ev_buf *b)
{
	static const u8 rule_b3[3] = { 1, 2, 4 };
	if (ctrl == 0) {
		b->num_valid_rules = 0;
		return 0;
	}
	if (ds ? ctrl >= 8 : (ctrl >= 4 && ctrl != OMCID_MC_US_STRIP))
		return OMCI_API_ERROR;
	for (u32 r = 0; r < 3; r++) {
		b->rule[r][0] = b->rule[r][1] = 0;
		evb_set(b->rule[r], 3, rule_b3[r]);
		evb_set(b->rule[r], 4, 0xa0);
	}
	/*@ OMCID-FIX(tv choice) (TASKS #740, ours): upstream OMCID_MC_US_STRIP takes the DOWNSTREAM control 1 template (G.988 "strip
	 * the outer tag", stock2's own bytes) into the upstream set — the three rules are the same, only the set differs. Reached
	 * only from the owner's TV choice (omcid_place_mc_tags): an OLT's control 4 is refused by the profile's validate (max 3) */
	mc_treatments(tci, ds ? mc_ds_tpl[ctrl - 1u] : ctrl == OMCID_MC_US_STRIP ? mc_ds_tpl[0] : mc_us_tpl[ctrl - 1u], b);
	b->num_valid_rules = 3;
	return 0;
}

/*@ CORRECTED vs 4.5.0 (stock2 @0x43e058; 4.5.0 programmed the MC ext-VLAN through the ME 171 path): for US (dir 0, control
 * us_ctrl) then DS (dir 1, control ds_ctrl), each control != 0: the ext-VLAN entry of key 309 << 16 | me_id (the VLAN group's
 * ext_vlan_idx_get, maps 39/40 — an error -> -1 "ExtVLAN index get failed"), FIO_GPE_EXT_VLAN_GET (1044 B, its error
 * returned), the rules + treatments, both TPIDs 0x8100 (sh @0x43e178/0x43e17a), FIO_GPE_EXT_VLAN_SET (its error returned).
 * Then the LAN port's MC ext-VLAN fields: egress = DS (enable = programmed, index), ingress = US — a direction left at control
 * 0 is written disabled with index 0. ⚠ The key class is 309 (0x01350000 @0x43e0c6) for a ME 310 instance (stock2's own). */
int omci_api_mcast_ext_vlan_set(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 us_ctrl, u16 us_tci, u8 ds_ctrl, u16 ds_tci)
{
	const u8 ctrl[2] = { us_ctrl, ds_ctrl };
	const u16 tci[2] = { us_tci, ds_tci };
	u32 idx[2] = { 0, 0 };
	u8 set[2] = { 0, 0 };
	u32 key = 0x01350000u | me_id;
	for (u32 d = 0; d < 2; d++) {
		struct mc_ev_buf b;
		int rc;
		if (ctrl[d] == 0)
			continue;
		if (omci_api_ext_vlan_idx_get(ctx, key, (u8)d, &idx[d]) != 0)
			return OMCI_API_ERROR;
		memset(&b, 0, sizeof b);
		b.index = idx[d];
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_GET, &b, (u32)sizeof b);
		if (rc != 0)
			return rc;
		rc = mc_rules_set(d == 1, ctrl[d], tci[d], &b);
		if (rc != 0)
			return rc;
		b.evt[0] = 0x81008100u;   /*@ output_tpid @8, input_tpid @10 (sh 0x8100 @0x43e178 / @0x43e17a) */
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_SET, &b, (u32)sizeof b);
		if (rc != 0)
			return rc;
		set[d] = 1;
	}
	return omci_api_lan_port_ext_vlan_mc_set(ctx, lan, set[1], (u8)idx[1], set[0], (u8)idx[0]);
}

/*@ CORRECTED vs 4.5.0 (stock2 @0x43e200): the US (map 39) then DS (map 40) entry of key 309 << 16 | me_id — a mapped one is
 * unmapped and deleted (ext_vlan_delete, its error returned) — then the LAN port's MC ext-VLAN fields all 0. */
int omci_api_mcast_ext_vlan_clear(struct omci_ctx *ctx, u16 me_id, u16 lan)
{
	u32 key = 0x01350000u | me_id;
	for (u8 d = 0; d < 2; d++) {
		u32 idx;
		if (omci_api_ext_vlan_idx_release(ctx, key, d, &idx) == OMCI_API_SUCCESS) {
			int rc = omci_api_ext_vlan_delete(ctx, idx);
			if (rc != 0)
				return rc;
		}
	}
	return omci_api_lan_port_ext_vlan_mc_set(ctx, lan, 0, 0, 0, 0);
}

/* the LAN port's multicast pair READ BACK from the hardware row (table 67) — 1 when
 * its four fields are exactly what omci_api_mcast_ext_vlan_set(me_id, lan, us_ctrl,., ds_ctrl,.) leaves: a direction with a
 * control enabled at the entry mapped for key 309 << 16 | me_id, a direction with control 0 disabled at index 0; 0 when they
 * are not (another writer's pair, a write that did not take); < 0 the row could not be read. The judge of "the pair is this
 * subscriber's" (omcid_place.c tv_realise). Not for a subscriber under a ZTE ME 65282, whose own builder writes the egress pair
 * with the ZTE key's entry. */ /*@ TASKS #842 (ours, no stock2 counterpart) */
int omci_api_mcast_ext_vlan_check(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 us_ctrl, u8 ds_ctrl)
{
	struct gpe_table_entry e;
	const u8 ctrl[2] = { us_ctrl, ds_ctrl };
	u32 key = 0x01350000u | me_id;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan & 0xffffu, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	for (u8 d = 0; d < 2; d++) {
		u32 en = d ? gte_get(&e, LP_EXT_VLAN_MC_EN_EGRESS) : gte_get(&e, LP_EXT_VLAN_MC_EN_INGRESS);
		u32 at = d ? gte_get(&e, LP_EXT_VLAN_MC_INDEX_EGRESS) : gte_get(&e, LP_EXT_VLAN_MC_INDEX_INGRESS);
		u32 idx;
		if (!ctrl[d]) {
			if (en || at)
				return 0;
		} else if (omci_api_ext_vlan_idx_lookup(key, d, &idx) != OMCI_API_SUCCESS || !en || at != (idx & 0x7fu)) {
			return 0;
		}
	}
	return 1;
}

/*@ TASKS #841 (ours): the LAN port's PLAIN egress set read back from its row (table 67 d3[15]) — 1 on, 0 off, < 0 unreadable. Why
 * the owner's TV choice needs it (DATA, the spare 2026-11-29, W1410 part TV1's record §5): a downstream frame of a joined group
 * meets the multicast egress set; every other downstream frame meets the plain egress pointer — its entry even with the enable
 * bit off (entry 0, the row's init value). Beside an enabled plain set only the joined TV takes the owner's tag. */
int omci_api_lan_port_plain_egress_on(struct omci_ctx *ctx, u16 lan)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	return gte_get(&e, LP_EXT_VLAN_ENABLE_EGRESS) ? 1 : 0;
}

/* (the gpe_lan_port_table (PE 67) MC ext-VLAN fields LP_EXT_VLAN_MC_*: omcid_vlan.h, beside the LAN row's plain ones) */

/*@ not in 4.5.0 (stock2 @0x446460): table_read(67, lan, 32) (a failure -> -1), the four fields, table_write (its result). */
int omci_api_lan_port_ext_vlan_mc_set(struct omci_ctx *ctx, u32 lan, u8 egress_en, u8 egress_idx, u8 ingress_en,
				      u8 ingress_idx)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan & 0xffffu, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, LP_EXT_VLAN_MC_EN_EGRESS, egress_en & 1u);
	gte_set(&e, LP_EXT_VLAN_MC_INDEX_EGRESS, egress_idx & 0x7fu);
	gte_set(&e, LP_EXT_VLAN_MC_EN_INGRESS, ingress_en & 1u);
	gte_set(&e, LP_EXT_VLAN_MC_INDEX_INGRESS, ingress_idx & 0x7fu);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_LAN_PORT, &e);
}

/*@ stock2 @0x44650c (DATA, 2026-10-14): table_read(67, lan & 0xffff, 32) (`li a1,67; li a3,32` @0x44651a; a failure -> -1);
 * the byte at entry+32 (data word 4's top byte) gets bit 3 = en & 1 (@0x446530-0x446546: word 4 bit 27); the halfword at
 * entry+24 (data word 2's top half) bits 3..9 = idx & 0x7f (@0x44654a-0x446562: word 2 bits 25..19); table_write (its
 * result, 0x444174). The egress pair of omci_api_lan_port_ext_vlan_mc_set, alone. */
int omci_api_lan_port_ext_vlan_mc_egress_set(struct omci_ctx *ctx, u32 lan, u8 en, u8 idx)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan & 0xffffu, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, LP_EXT_VLAN_MC_EN_EGRESS, en & 1u);
	gte_set(&e, LP_EXT_VLAN_MC_INDEX_EGRESS, idx & 0x7fu);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_LAN_PORT, &e);
}

/*@ stock2 @0x443d48 (DATA, 2026-10-14; 310's shutdown calls it after a successful @0x43e200, @0x41f0b2): key = me_id |
 * 0xff020000 (the pool word @0x443d8c: ME 65282, ZTE's extended MC operations profile); map 40 (the DS ext-VLAN map) looked
 * up (0x434de0) — found: unmapped (0x4352a0) and the entry deleted (0x439fc4; an error returned as is); then, found or not,
 * the LAN port's egress MC ext-VLAN pair (0, 0) through 0x44650c, whose result is returned. */
int omci_api_mcast_zte_ext_vlan_clear(struct omci_ctx *ctx, u16 me_id, u16 lan)
{
	u32 idx;
	if (omci_api_ext_vlan_idx_release(ctx, 0xff020000u | me_id, 1, &idx) == OMCI_API_SUCCESS) {
		int rc = omci_api_ext_vlan_delete(ctx, idx);
		if (rc != 0)
			return rc;
	}
	return omci_api_lan_port_ext_vlan_mc_egress_set(ctx, lan, 0, 0);
}

/* ========================================================== 310 + ZTE ME 65282: the subscriber's DS MC ext-VLAN ====== */
/*@ the two templates of 0x4438f0 (DATA: the literal pool @0x443d24 -> 0x4901fc for control 1, @0x443d20 -> 0x4901e4 for
 * control 2; 2 entries x 12 B, read from the file). Per entry: [0..2] rule byte 3 bits 0..2, [3] rule byte 2 bit 4 AND the
 * per-row switch, [4] treatment byte 3 bits 3..0, [6..7] treatment VID (0xffff = the row's), [8] treatment byte 1 bits
 * 3..1, [9] / [10] treatment byte 4 bits 1 / 2; [5] and [11] are not read. */
static const u8 zte_tpl_c1[24] = { 0x00, 0x01, 0x00, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00,
				   0x00, 0x00, 0x01, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00 };
static const u8 zte_tpl_c2[24] = { 0x00, 0x01, 0x00, 0x00, 0x09, 0x00, 0xff, 0xff, 0x01, 0x01, 0x01, 0x00,
				   0x00, 0x00, 0x01, 0x01, 0x09, 0x00, 0xff, 0xff, 0x01, 0x01, 0x00, 0x00 };

/*@ one rule + treatment of 0x4438f0 at index b->num_valid_rules (both 8-B words cleared first, `jalx memset` x 2 @0x443a8e /
 * @0x443a98 and @0x443bde / @0x443be8). The rule: byte 3 bits 0..2 = template [0..2] & 1, byte 2 bit 4 = [3] & 1, the
 * 12-bit `filt` in byte 0 bit 0 (bit 11) / byte 1 (bits 10..3) / byte 2 bits 7..5 (bits 2..0), byte 4 |= 0x80. The
 * treatment: byte 7 |= 0x0f, byte 3 = vid low nibble << 4 | [4] & 15, byte 2 = vid bits 11..4, byte 1 = vid bit 12 |
 * ([8] & 7) << 1, byte 4 = ([9] & 1) << 1 | ([10] & 1) << 2 (DATA @0x443a9e-0x443ba8; the single-rule arm @0x443bee-0x443ce2
 * is the same with filt 0). */
static void zte_rule(struct mc_ev_buf *b, const u8 *t, u16 filt, u16 vid)
{
	u32 *r = b->rule[b->num_valid_rules], *tr = b->treat[b->num_valid_rules];
	r[0] = r[1] = 0;
	tr[0] = tr[1] = 0;
	evb_set(r, 3, (u8)((t[0] & 1u) | ((t[1] & 1u) << 1) | ((t[2] & 1u) << 2)));
	evb_set(r, 0, (u8)((filt >> 11) & 1u));
	evb_set(r, 1, (u8)(filt >> 3));
	evb_set(r, 2, (u8)(((filt & 7u) << 5) | ((t[3] & 1u) << 4)));
	evb_set(r, 4, 0x80);
	evb_set(tr, 7, 0x0f);
	evb_set(tr, 3, (u8)(((vid & 15u) << 4) | (t[4] & 15u)));
	evb_set(tr, 2, (u8)(vid >> 4));
	evb_set(tr, 1, (u8)(((vid >> 12) & 1u) | ((t[8] & 7u) << 1)));
	evb_set(tr, 4, (u8)(((t[9] & 1u) << 1) | ((t[10] & 1u) << 2)));
	b->num_valid_rules++;
}

/*@ stock2 @0x4438f0 (DATA, 2026-10-15; 310's update calls it after a successful @0x43e058 when a ZTE ME 65282 of the profile's
 * instance exists, @0x41ef8a): (api, me_id = the 310 instance, lan, ctrl = 65282 attr 1, n = attr 2, rows = attr 3).
 *  - ctrl 1 / 2 pick a template (@0x443900-0x443936); any other control: the LAN port's EGRESS MC ext-VLAN pair (0, 0)
 *    through 0x44650c, its result returned (@0x44392c) — no index taken, an earlier ZTE entry stays mapped;
 *  - the DS entry of key 0xff02 << 16 | me_id (pool word @0x443d28; ext_vlan_idx_get 0x43a0e4 dir 1) — an error -> -1
 *    "ExtVLAN index get failed";
 *  - FIO_GPE_EXT_VLAN_GET 0xc4140508 (1044 B, its error returned as is, @0x4439ac);
 *  - n >= 7, or max_vlans < 2 * n -> -1 "Too many VLAN translations specified!" (@0x4439b8-0x4439c2; the entry stays);
 *  - both TPIDs 0x8100 (sh @0x443a0c / @0x443a1a), 0 valid rules (@0x443a12), then per template entry: entry byte 3 != 0,
 *    or its VID 0xffff -> one rule per row (rows are 4 B: filt = BE16 @0, the treatment VID BE16 @2 & 0xfff when the
 *    template's is 0xffff, @0x443a50-0x443bbe), else ONE rule with filt 0 and the template's VID & 0x1fff (0xffff -> 0)
 *    (@0x443bc0-0x443cea);
 *  - FIO_GPE_EXT_VLAN_SET 0x84120509 (1044 B, @0x443d0c; its error returned), then the egress pair (1, index) through
 *    0x44650c, whose result is returned (@0x443d14 -> 0x44392c). */
int omci_api_mcast_zte_ext_vlan_set(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 ctrl, u8 n, const u8 *rows)
{
	const u8 *tpl;
	struct mc_ev_buf b;
	u32 idx = 0;
	int rc;
	if (ctrl == 1)
		tpl = zte_tpl_c1;
	else if (ctrl == 2)
		tpl = zte_tpl_c2;
	else
		return omci_api_lan_port_ext_vlan_mc_egress_set(ctx, lan, 0, 0);
	if (omci_api_ext_vlan_idx_get(ctx, 0xff020000u | me_id, 1, &idx) != 0)
		return OMCI_API_ERROR;
	memset(&b, 0, sizeof b);
	b.index = idx;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_GET, &b, (u32)sizeof b);
	if (rc != 0)
		return rc;
	if (n >= 7u || b.max_vlans < 2u * n)
		return OMCI_API_ERROR;
	b.evt[0] = 0x81008100u;   /* output_tpid @8, input_tpid @10 */
	b.num_valid_rules = 0;
	for (u32 e = 0; e < 2; e++, tpl += 12) {
		u16 tvid = (u16)((u32)tpl[6] << 8 | tpl[7]);
		if (tpl[3] != 0 || tvid == 0xffffu) {
			for (u32 i = 0; i < n; i++) {
				const u8 *row = rows + 4u * i;
				u16 filt = (u16)((u32)row[0] << 8 | row[1]), y = (u16)((u32)row[2] << 8 | row[3]);
				zte_rule(&b, tpl, filt, tvid == 0xffffu ? (u16)(y & 0xfffu) : (u16)(tvid & 0x1fffu));
			}
		} else {
			zte_rule(&b, tpl, 0, tvid == 0xffffu ? 0 : (u16)(tvid & 0x1fffu));
		}
	}
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_SET, &b, (u32)sizeof b);
	if (rc != 0)
		return rc;
	return omci_api_lan_port_ext_vlan_mc_egress_set(ctx, lan, 1, (u8)idx);
}

/* almd (stock2 0x435694): map 22's pairs (multicast GEM IWTP id -> GEM port network CTP id) */
void omci_mcast_maps_visit(omci_map_visit_fn fn, void *user)
{
	if (!fn)
		return;
	for (u32 i = 0; i < map22.n; i++)
		fn(user, 22, map22.id[i], map22.ctp[i]);
}
