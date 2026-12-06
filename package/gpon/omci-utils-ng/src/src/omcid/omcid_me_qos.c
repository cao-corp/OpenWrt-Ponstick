/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_me_qos.c — the QoS handler group (TASKS #375): Priority queue (277), Traffic scheduler (278), Traffic
 * descriptor (280). Copies groups 1-2's pattern: model attribute tables (DATA: src/omcid/me_desc/omcid751_me.json — stock2's
 * me_class records 0x46e980 / 0x4714f8 / 0x470e10), the shared dp_create / dp_set / omci_generic_get, and me_update hooks
 * driving omcid_api_qos.c.
 *
 * D6 per class (stock2 me_class record +0x600 init, +0x604 shutdown, +0x608 validate, +0x60c update, +0x588 actions):
 *   277  update 0x422a3c · shutdown 0x422c4c · init 0x422ca8 · validate = the generic 0x42a980 · actions Set/Get only ·
 *        attrs 2 AND 3 carry the get handler alloc_queue_size_get 0x422d00.
 *   278  update 0x424514 · validate 0x4245b8 · shutdown 0x424664 · init generic · actions Set/Get only.
 *   280  update 0x424254 · shutdown 0x424344 · init 0x424398 (generic) · validate generic · Create/Delete/Set/Get.
 * 277 and 278 have no OLT Create: stock2 builds them from the MIB template (me_init -> me_data_write -> me_update with
 * is_initialized false = the CREATE arm). Our template loader does not exist yet; whoever creates them must call the
 * class's update once (the tests do exactly that).
 */
#include "omcid_qos.h"
#include "base/base.h"

static u32 q32(const u8 *d, u16 off)
{
	return (u32)d[off] << 24 | (u32)d[off + 1] << 16 | (u32)d[off + 2] << 8 | d[off + 3];
}

/* ================================================================================ 280 Traffic descriptor ===== */
static const struct me_attr td_attrs[] = {
	{ .number = 1, .size = 4, .offset = 0,  .readable = 1, .writable = 1, .name = "CIR" },
	{ .number = 2, .size = 4, .offset = 4,  .readable = 1, .writable = 1, .name = "PIR" },
	{ .number = 3, .size = 4, .offset = 8,  .readable = 1, .writable = 1, .name = "CBS" },
	{ .number = 4, .size = 4, .offset = 12, .readable = 1, .writable = 1, .name = "PBS" },
	{ .number = 5, .size = 1, .offset = 16, .readable = 1, .writable = 1, .name = "Color mode" },
	{ .number = 6, .size = 1, .offset = 17, .readable = 1, .writable = 1, .name = "Ingress color marking" },
	{ .number = 7, .size = 1, .offset = 18, .readable = 1, .writable = 1, .name = "Egress color marking" },
	{ .number = 8, .size = 1, .offset = 19, .readable = 1, .writable = 1, .name = "Meter type" },
};

/* me_update (DATA: stock2 @0x424254): CIR = data 0-3, PIR = 4-7 (big-endian), both x125 when the IOP mask has 0x10
 * (omci_iop_mask_isset(ctx, 16) @0x4242a0 — OLT rates in kbit/s -> bytes/s; MrLenin's DIVERGENCES §11b lists 5 isset
 * calls and misses this sixth); then omci_api_traffic_descriptor_update(me_id, cir, pir, cbs 8-11, pbs 12-15, color
 * mode 16, ingress 17, egress 18, meter type 19). Failure -> -13. CORRECTED vs 4.5.0 (no IOP x125).
 * OMCID-FIX(td rate saturates) — W1433 AU6: stock2's x125 is a 32-bit multiply, so a rate above 34,359,738 kbit/s wrapped —
 * some wraps into the accepted range (34,400,000 -> 5,032,704 B/s, a 40-Mbit/s shaper for a 34-Gbit/s descriptor). The
 * product is taken in 64 bits and saturates at 0xFFFFFFFF: every such rate is above OMCID_TD_RATE_MAX, so it is refused as
 * every other out-of-range rate is; nothing in range changes, and no value gains a meaning it did not have. */
static u32 td_kbit_to_bytes(u32 kbit)
{
	u64 b = (u64)kbit * 125u;
	return b > 0xffffffffu ? 0xffffffffu : (u32)b;
}

static enum omci_result td_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	u32 cir = q32(d, 0), pir = q32(d, 4);
	(void)mib;
	if (omcid_iop_isset(ctx, 0x10u)) {
		cir = td_kbit_to_bytes(cir);
		pir = td_kbit_to_bytes(pir);
	}
	return omci_api_traffic_descriptor_update(ctx, me->instance, cir, pir, q32(d, 8), q32(d, 12),
						  d[16], d[17], d[18], d[19]) ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}


/* ================================================================================= 278 Traffic scheduler ===== */
static const struct me_attr ts_attrs[] = {
	{ .number = 1, .size = 2, .offset = 0, .readable = 1, .writable = 0, .name = "T-CONT ptr" },
	{ .number = 2, .size = 2, .offset = 2, .readable = 1, .writable = 0, .name = "Traffic scheduler ptr" },
	{ .number = 3, .size = 1, .offset = 4, .readable = 1, .writable = 0, .name = "Policy" },
	{ .number = 4, .size = 1, .offset = 5, .readable = 1, .writable = 1, .name = "Priority/weight" },
};

/* me_validate (DATA: stock2 @0x4245b8): the generic validate; a T-CONT pointer in 1..0xfffe must resolve (else attr 1,
 * 0x8000), a scheduler pointer in 1..0xfffe must resolve (else attr 2, 0x4000). CONFIRMED vs 4.5.0 l.29-72. */
static enum omci_result ts_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	u16 t = get_be16(data), s = get_be16(data + 2);
	(void)me;
	if ((u16)(t - 1u) < 0xfffeu && !mib_me_find(mib, 262, t))
		*exec_mask |= 0x8000u;
	if ((u16)(s - 1u) < 0xfffeu && !mib_me_find(mib, 278, s))
		*exec_mask |= 0x4000u;
	return OMCI_MR_OK;
}

/* me_update (DATA: stock2 @0x424514): not initialized -> omci_api_traffic_scheduler_create, else _update, both (me_id,
 * T-CONT 0-1, scheduler 2-3, policy 4, weight 5). Failure -> -13. CONFIRMED vs 4.5.0 l.74-116. */
static enum omci_result ts_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	int rc;
	(void)mib;
	if (!(me->flags & OMCI_ME_F_INITIALIZED)) {
		rc = omci_api_traffic_scheduler_create(ctx, me->instance, get_be16(d), get_be16(d + 2), d[4], d[5]);
		me->flags |= OMCI_ME_F_INITIALIZED;
	} else {
		rc = omci_api_traffic_scheduler_update(ctx, me->instance, get_be16(d), get_be16(d + 2), d[4], d[5]);
	}
	return rc ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

/* =================================================================================== 277 Priority queue ===== */
static const struct me_attr pq_attrs[] = {
	{ .number = 1,  .size = 1, .offset = 0,  .readable = 1, .writable = 0, .name = "Queue config option" },
	{ .number = 2,  .size = 2, .offset = 1,  .readable = 1, .writable = 0, .name = "Maximum queue size" },
	{ .number = 3,  .size = 2, .offset = 3,  .readable = 1, .writable = 1, .name = "Allocated queue size" },
	{ .number = 4,  .size = 2, .offset = 5,  .readable = 1, .writable = 1, .name = "Discard-block cntr reset" },
	{ .number = 5,  .size = 2, .offset = 7,  .readable = 1, .writable = 1, .name = "Discarded-block thr" },
	{ .number = 6,  .size = 4, .offset = 9,  .readable = 1, .writable = 1, .name = "Related port" },
	{ .number = 7,  .size = 2, .offset = 13, .readable = 1, .writable = 1, .name = "Traffic scheduler ptr" },
	{ .number = 8,  .size = 1, .offset = 15, .readable = 1, .writable = 1, .name = "Weight" },
	{ .number = 9,  .size = 2, .offset = 16, .readable = 1, .writable = 1, .name = "Back pressure operation" },
	{ .number = 10, .size = 4, .offset = 18, .readable = 1, .writable = 1, .name = "Back pressure time" },
	{ .number = 11, .size = 2, .offset = 22, .readable = 1, .writable = 1, .name = "Back pressure occur thr" },
	{ .number = 12, .size = 2, .offset = 24, .readable = 1, .writable = 1, .name = "Back pressure clear thr" },
	{ .number = 13, .size = 8, .offset = 26, .readable = 1, .writable = 1, .name = "Packet drop queue thr" },
	{ .number = 14, .size = 2, .offset = 34, .readable = 1, .writable = 1, .name = "Packet drop max_p" },
	{ .number = 15, .size = 1, .offset = 36, .readable = 1, .writable = 1, .name = "Queue drop w_q" },
	{ .number = 16, .size = 1, .offset = 37, .readable = 1, .writable = 1, .name = "Drop precedence marking" },
};

/* the attribute mask the running update was called with (stock2's me_update gets it as an argument; ours does not —
 * framework gap, reported): 0xFFFF for the MIB-build create (me_init writes every attribute), the request's mask while
 * pq_set runs dp_set. */
static u16 pq_upd_mask = 0xFFFFu;

static void pq_params(const u8 *d, struct omci_pq_params *p)
{
	p->discard_block_cnt_reset_interval = get_be16(d + 5);
	p->discard_block_thr = get_be16(d + 7);
	p->weight = d[15];
	p->back_pressure_oper = get_be16(d + 16);
	p->back_pressure_time = q32(d, 18);
	p->back_pressure_occur_thr = get_be16(d + 22);
	p->back_pressure_clear_thr = get_be16(d + 24);
	p->green_min = get_be16(d + 26);
	p->green_max = get_be16(d + 28);
	p->yellow_min = get_be16(d + 30);
	p->yellow_max = get_be16(d + 32);
	p->prob_green = d[34];
	p->prob_yellow = d[35];
	p->avg_coef = d[36];
	p->dpcm = d[37];
}

/* drop_precedence_color_marking_refresh (DATA: stock2 @0x4228f4): an upstream queue (me_id bit 15) sets LAN 0..3's US
 * marking, a downstream one only its UNI's LAN (uni2lan(related_port >> 16); failure: "uni2port get failed", stop) — a
 * set failure stops; then EVERY MAC bridge port configuration data ME (47) is re-applied (me_refresh @0x40b6a0 = its
 * me_update with all attributes), in instance order — unless the walk reaches 128 ports, where the collecting walker
 * @0x4227b0 aborts the walk and nothing is refreshed ("Bridge Ports find failed"). CONFIRMED vs 4.5.0 l.142-220 in shape
 * (7.5.1 stops at 128 instead of OMCI_API_MAC_BRIDGE_PORT_CONFIG_DATA_MAX). */
static void pq_dpcm_refresh(struct omci_ctx *ctx, struct mib *mib, u16 me_id, u32 related_port, u8 dpcm)
{
	bool up = (me_id >> 15) != 0;
	u8 lan = 0, end = 3;
	struct me *bp[128];
	u32 n = 0;
	if (!up) {
		if (omci_api_uni2lan(ctx, (u16)(related_port >> 16), &lan) != 0)
			return;
		end = lan;
	}
	for (; lan <= end; lan++)
		if (omci_api_priority_queue_drop_precedence_color_marking_set(ctx, up ? 1u : 2u, lan, dpcm) != 0)
			return;
	for (struct me *m = mib_me_next(mib, 47, NULL); m; m = mib_me_next(mib, 47, m)) {
		bp[n++] = m;
		if (n >= 128u)
			return;   /* the walker's -1 at 128 aborts the walk: no refresh */
	}
	for (u32 i = 0; i < n; i++)
		(void)omcid_me_refresh(ctx, mib, bp[i]);   /* me_refresh 0x40b6a0; "Refresh error %d" only logged */
}

/* me_update (DATA: stock2 @0x422a3c): not initialized -> omci_api_priority_queue_create(me_id, related port 9-12,
 * scheduler 13-14, the 15 parameters); else — a scheduler pointer of 0 first forces the weight (attr 8) to 0 in the
 * stored data (@0x422b2a-0x422b30) — omci_api_priority_queue_update(me_id, the 15). Then, when the OMCC version is in
 * mask 1020 and attr 16 (drop precedence colour marking, mask bit 0x0001) is in the update's attribute mask, the colour
 * marking refresh. The api result decides: failure -> -13. CORRECTED vs 4.5.0: no alloc_queue_size argument (attr 3
 * reaches no driver call), the weight-0 rule, the OMCC gate on the refresh. */
static enum omci_result pq_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u8 *d = me->data;
	struct omci_pq_params p;
	int rc;
	if (!(me->flags & OMCI_ME_F_INITIALIZED)) {
		pq_params(d, &p);
		rc = omci_api_priority_queue_create(ctx, me->instance, q32(d, 9), get_be16(d + 13), &p);
		me->flags |= OMCI_ME_F_INITIALIZED;
	} else {
		if (get_be16(d + 13) == 0)
			d[15] = 0;
		pq_params(d, &p);
		rc = omci_api_priority_queue_update(ctx, me->instance, &p);
	}
	if (omcid_omcc_isset(ctx, 1020u) && (pq_upd_mask & 0x0001u))
		pq_dpcm_refresh(ctx, mib, me->instance, q32(d, 9), d[37]);
	return rc ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

static enum omci_result pq_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			       const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result r;
	pq_upd_mask = req->content_len >= 2 ? (u16)((u32)req->content[0] << 8 | req->content[1]) : 0u;
	r = dp_set(ctx, mib, me, req, rsp);
	pq_upd_mask = 0xFFFFu;
	return r;
}

/* Get: stock2's Get core (get_handle_helper 0x429aec -> me_attr_read_with_interval 0x40acc0 -> me_data_read 0x40ab28) reads
 * the WHOLE ME — every attribute's get handler — once per requested attribute that fits the reply, whatever it asks for:
 * attrs 2 and 3 both carry alloc_queue_size_get @0x422d00 -> omci_api_priority_queue_alloc_size_get @0x440654, so a Get of
 * ANY 277 attribute issues two FIO_GPE_EGRESS_QUEUE_CFG_GET per read (#375 2026-10-14: the readback Gets of attr 7, stock2
 * two calls, ours none — ours fetched only a requested 2 / 3, the 4.5.0 me_data_fetch). The values go into the reply only,
 * never into the stored data. A pass whose getter fails fails ITS attribute (me_data_read's error through
 * me_attr_read_with_interval 0x40acc0 -> get_handle_helper @0x429b6a: the bit joins the execution mask, no value) -> 9 with
 * attribute mask 0. */
static enum omci_result pq_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			       const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct me tmp;
	u16 mask, failed = 0;
	u32 used = 0, max;
	if (req->content_len < 2)
		return omci_generic_get(ctx, mib, me, req, rsp);
	mask = (u16)((u32)req->content[0] << 8 | req->content[1]);
	max = req->extended ? 1959u : OMCI_BASELINE_GET_VALUES_MAX;
	tmp = *me;
	for (u8 a = 1; a <= 16; a++) {          /* one whole-ME read per requested attribute that fits (0x429b2a-0x429b8e) */
		const struct me_attr *at = NULL;
		bool bad = false;
		if (!(mask & (0x8000u >> (a - 1))))
			continue;
		for (u8 i = 0; i < me->cls->nattr; i++)
			if (me->cls->attrs[i].number == a)
				at = &me->cls->attrs[i];
		if (at && used + at->size > max)   /* an attribute the class lacks: size 0, still read (omcid_get_read_count) */
			break;
		for (u8 n = 2; n <= 3; n++) {   /* me_data_read: every getter, in attribute order; the first error ends
						 * the pass (the walker 0x40a9d4 returns it @0x40aab8-0x40aad0) */
			u16 v = 0;
			if (omci_api_priority_queue_alloc_size_get(ctx, me->instance, &v) != 0) {
				bad = true;
				break;
			}
			tmp.data[n == 2 ? 1 : 3] = (u8)(v >> 8);
			tmp.data[n == 2 ? 2 : 4] = (u8)v;
		}
		if (bad)
			failed |= (u16)(0x8000u >> (a - 1));
		else
			used += at ? at->size : 0u;
	}
	return omci_generic_get_failed(ctx, mib, &tmp, req, rsp, failed);
}

/* the same two getters inside the MIB-upload snapshot (stock2 me_data_read @0x40b9c6 runs every attribute's get handler; its
 * result is not tested): attrs 2 and 3 into the copy, never into me.data (framework merge 2026-10-14 — DATA: the harness
 * startup stream's 144 FIO_GPE_EQUEUE_CFG_GET rows 412-555 = 72 priority queues x 2) */
static int pq_data_read(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data)
{
	(void)mib;
	for (u8 n = 2; n <= 3; n++) {
		u16 v = 0;
		if (omci_api_priority_queue_alloc_size_get(ctx, me->instance, &v) != 0)
			continue;
		data[n == 2 ? 1 : 3] = (u8)(v >> 8);
		data[n == 2 ? 2 : 4] = (u8)v;
	}
	return 0;
}

/* ================================================================================ shutdowns (ctx-carrying) == */
/* DATA: 277 me_shutdown @0x422c4c -> omci_api_priority_queue_destroy (stock2 also decrements a PQ counter at omci
 * ctx+5448, incremented by me_init @0x422ca8 — not modelled: nothing in this group reads it; ONU2-G's "Total priority
 * queue number" is the equipment group's); 278 @0x424664 -> omci_api_traffic_scheduler_destroy; 280 @0x424344 ->
 * omci_api_traffic_descriptor_destroy; 262 / 268 -> omcid_me_datapath.c. Failure -> -13. */
/* the class shutdown hook (framework merge 2026-10-14): Delete and the MIB rebuild both reach it through mib_me_delete,
 * as stock2's generic delete and mib_destroy both run me_shutdown */
void omcid_qos_shutdown_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)omcid_qos_me_shutdown(ctx, mib, me);
}

enum omci_result omcid_qos_me_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	int rc;
	switch (me->class_id) {
	case 262: return omcid_tcont_shutdown(ctx, mib, me);
	case 268: return omcid_gemctp_shutdown(ctx, mib, me);
	case 277: rc = omci_api_priority_queue_destroy(ctx, me->instance); break;
	case 278: rc = omci_api_traffic_scheduler_destroy(ctx, me->instance); break;
	case 280: rc = omci_api_traffic_descriptor_destroy(ctx, me->instance); break;
	default:  return OMCI_MR_UNKNOWN_ME;
	}
	return rc ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

/* ================================================================================ the static me_class tables = */
static const struct me_class me_pq = {
	.class_id = 277, .name = "Priority queue",
	.attrs = pq_attrs, .nattr = (u8)ARRAY_LEN(pq_attrs), .data_size = 38,
	.sbc_mask = 0,   /* ONU-created from the MIB template (no 'S' in the model) */
	.update = pq_update,
	.shutdown_ex = omcid_qos_shutdown_ex,
	.data_read = pq_data_read,
	.actions = {
		[OMCI_ACT_GET] = pq_get,
		[OMCI_ACT_SET] = pq_set,
	},
};

static const struct me_class me_ts = {
	.class_id = 278, .name = "Traffic scheduler",
	.attrs = ts_attrs, .nattr = (u8)ARRAY_LEN(ts_attrs), .data_size = 6,
	.sbc_mask = 0,   /* ONU-created from the MIB template */
	.validate = ts_validate,
	.update = ts_update,
	.shutdown_ex = omcid_qos_shutdown_ex,
	.actions = {
		[OMCI_ACT_GET] = omci_generic_get,
		[OMCI_ACT_SET] = dp_set,
	},
};

static const struct me_class me_td = {
	.class_id = 280, .name = "Traffic descriptor",
	.attrs = td_attrs, .nattr = (u8)ARRAY_LEN(td_attrs), .data_size = 20,
	.sbc_mask = 0xFF00,   /* set-by-create attrs 1-8 (DATA: model prop 'S') */
	.update = td_update,
	.shutdown_ex = omcid_qos_shutdown_ex,
	.actions = {
		[OMCI_ACT_CREATE] = dp_create,
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class *const qos_classes[] = { &me_pq, &me_ts, &me_td };

/* registered, not auto-instantiated; its state lives in ctx->api.qos (emptied by the base group's MIB-Reset hook) */
static const struct omcid_group qos_group = { "qos", qos_classes, (u32)ARRAY_LEN(qos_classes), NULL, 0, NULL };
OMCID_GROUP(qos_group);
