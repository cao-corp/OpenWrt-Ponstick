/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test_qos.c — the QoS group's tests: ME 277/278/280, the T-CONT mapper, the GEM-CTP legs, the MAC
 * bridge-port meters. Each test builds its own ctx + MIB. The driver is the shared capture shim in `fake` mode (GPE
 * table rows) wrapped by qs_issue, which logs EVERY ioctl id in order and answers the QoS ioctls from a small model
 * (T-CONT slots, meters, egress-queue configs, exception profiles, SCE constants) — so a test asserts the exact ioctl
 * stream and the exact struct bytes stock2's omcid would issue (stock2 VAs in omcid_api_qos.c / omcid_me_qos.c). */ /*@ TASKS #375 */
#include "omcid_test.h"
#include "omcid_qos.h"
#include "omcid_mcast.h" /* GE2: the multicast IWTP map the type-6 bridge port reads */
#include "omcid_equip.h"   /* OMCID_IOC_GTC_SERIAL_NUMBER_GET: the 268 validates read ONU-G through its getters */
#include "base/base.h"
#include <string.h>
#include <stdio.h>     /* the template fixture on the host */ /*@ W1151 */
#include "io/io.h"     /* the template fixture on MIPS */ /*@ W1151 */
#include "omcid_uni.h" /* OMCID_IOC_ONU_PORTMAP_GET for the template build */ /*@ W1151 */
#include <sys/socket.h>

#define QS_LOG 1024u
static struct qs {
	u32 cmd[QS_LOG], n;
	u32 fail_cmd, fail_left;               /* the next fail_left issues of fail_cmd return -1 */
	struct gpe_tcont tcont[32];
	u32 next_meter;
	struct gpe_equeue_cfg eq[256];
	struct gpe_equeue_create eqc[256];
	u32 path_epn, path_leaf;
	u32 sched_level;
	u32 gem_blk_len;
	struct gpe_exception_profile_cfg exc[8];
	struct gpe_ani_exception_cfg ani[256];
	u32 sce[OMCID_SCE_CONSTANTS_WORDS];
	u32 sce_sets;
	u32 absent_gem, add_gpix;
	u32 gem_enc;                           /* the decryption bit GEM_PORT_GET answers (gpe_gem_port_get +0x18) */
	struct gpe_gem_port gem_set;           /* the last GEM_PORT_SET */
	struct gpe_gem_port gem_state[8];      /* per Port-ID, what the SETs left (n_gem_state used): GET answers it */
	u32 n_gem_state;
	struct gpe_meter_cfg meter[16];        /* last METER_CFG_SET per meter index (< 16) */
	struct gpe_token_bucket_shaper_cfg tbs[16];
	struct gpe_sched_create sched_last;
	struct gpe_scheduler_cfg schedcfg[256];
	struct gpe_token_bucket_shaper tbs_create_last, tbs_delete_last;
	u16 tbs_created[256], tbs_sbin[256];   /* TBS_CREATEs per shaper index, and the input of the last one */ /*@ W1151 */
	u32 last_u32[0x100];                   /* the 4-B payload of the last ioctl with that _IOC_NR (DELETE / ENABLE ids) */
} Q;

static int qs_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	u32 nr = cmd & 0xffu;
	if (Q.n < QS_LOG)
		Q.cmd[Q.n++] = cmd;
	(void)cap_issue(ctx, cmd, data, size);         /* records the REQUEST bytes + the fake GPE table store */
	if (Q.fail_left && cmd == Q.fail_cmd) {
		Q.fail_left--;
		return -1;
	}
	if (size == 4u)
		Q.last_u32[nr] = *(u32 *)data;
	switch (cmd) {
	case OMCID_IOC_GPE_TCONT_GET: {
		struct gpe_tcont *t = data;
		if (t->tcont_idx < 32u)
			*t = Q.tcont[t->tcont_idx];
		break;
	}
	case OMCID_IOC_GPE_TCONT_SET: {
		struct gpe_tcont *t = data;
		if (t->tcont_idx < 32u)
			Q.tcont[t->tcont_idx] = *t;
		break;
	}
	case OMCID_IOC_GPE_METER_CREATE:
		*(u32 *)data = Q.next_meter++;
		break;
	case OMCID_IOC_GPE_METER_CFG_SET: {
		struct gpe_meter_cfg *m = data;
		if (m->index < 16u)
			Q.meter[m->index] = *m;
		break;
	}
	case OMCID_IOC_GPE_TBS_CFG_SET: {
		struct gpe_token_bucket_shaper_cfg *s = data;
		if (s->index < 16u)
			Q.tbs[s->index] = *s;
		break;
	}
	case OMCID_IOC_GPE_TBS_CREATE: {
		const struct gpe_token_bucket_shaper *s = data;
		Q.tbs_create_last = *s;
		if (s->index < 256) {
			Q.tbs_created[s->index]++;
			Q.tbs_sbin[s->index] = (u16)s->tbs_scheduler_block_input;
		}
		break;
	}
	case OMCID_IOC_GPE_TBS_DELETE: Q.tbs_delete_last = *(struct gpe_token_bucket_shaper *)data; break;
	case OMCID_IOC_GPE_EQUEUE_CFG_GET: {
		struct gpe_equeue_cfg *c = data;
		u32 i = c->index & 0xffu;
		*c = Q.eq[i];
		c->index = i;
		break;
	}
	case OMCID_IOC_GPE_EQUEUE_CFG_SET: {
		struct gpe_equeue_cfg *c = data;
		Q.eq[c->index & 0xffu] = *c;
		break;
	}
	case OMCID_IOC_GPE_EQUEUE_CREATE: {
		struct gpe_equeue_create *q = data;
		Q.eqc[q->index & 0xffu] = *q;
		break;
	}
	case OMCID_IOC_GPE_EQUEUE_GET: {
		struct gpe_equeue_create *q = data;
		*q = Q.eqc[q->index & 0xffu];
		break;
	}
	case OMCID_IOC_GPE_EQUEUE_PATH_GET: {
		struct gpe_equeue_path *p = data;
		p->epn = Q.path_epn;
		p->info[0].leaf = Q.path_leaf;
		break;
	}
	case OMCID_IOC_GPE_SCHED_GET: ((struct gpe_sched_create *)data)->level = Q.sched_level; break;
	case OMCID_IOC_GPE_SCHED_CREATE: Q.sched_last = *(struct gpe_sched_create *)data; break;
	case OMCID_IOC_GPE_SCHED_CFG_GET: {
		struct gpe_scheduler_cfg *c = data;
		u32 i = c->index & 0xffu;
		*c = Q.schedcfg[i];
		c->index = i;
		break;
	}
	case OMCID_IOC_GPE_SCHED_CFG_SET: Q.schedcfg[((struct gpe_scheduler_cfg *)data)->index & 0xffu] = *(struct gpe_scheduler_cfg *)data; break;
	case OMCID_IOC_GPE_CFG_GET: ((struct gpe_cfg *)data)->gem_blk_len = Q.gem_blk_len; break;
	case OMCID_IOC_GPE_EXC_PROFILE_CFG_GET: {
		struct gpe_exception_profile_cfg *p = data;
		u32 i = p->exception_profile & 7u;
		*p = Q.exc[i];
		p->exception_profile = i;
		break;
	}
	case OMCID_IOC_GPE_EXC_PROFILE_CFG_SET: Q.exc[((struct gpe_exception_profile_cfg *)data)->exception_profile & 7u] = *(struct gpe_exception_profile_cfg *)data; break;
	case OMCID_IOC_GPE_ANI_EXC_CFG_GET: {
		struct gpe_ani_exception_cfg *a = data;
		*a = Q.ani[a->gem_port_index & 0xffu];
		break;
	}
	case OMCID_IOC_GPE_ANI_EXC_CFG_SET: Q.ani[((struct gpe_ani_exception_cfg *)data)->gem_port_index & 0xffu] = *(struct gpe_ani_exception_cfg *)data; break;
	case OMCID_IOC_GPE_SCE_CONSTANTS_GET: memcpy(data, Q.sce, sizeof Q.sce); break;
	case OMCID_IOC_GPE_SCE_CONSTANTS_SET: memcpy(Q.sce, data, sizeof Q.sce); Q.sce_sets++; break;
	case OMCID_IOC_GPE_GEM_PORT_GET: {
		struct gpe_gem_port *g = data;
		if (g->gem_port_id == Q.absent_gem)
			return -1;
		for (u32 i = 0; i < Q.n_gem_state; i++)
			if (Q.gem_state[i].gem_port_id == g->gem_port_id) {
				/* as gpe_gem_port_get: gpix + direction from the shadow, is_omci / is_mc from the GPIX's ingress
				 * config, which ictrlg_gem_port_set writes only for a port with downstream */
				*g = Q.gem_state[i];
				g->gem_port_enable = 1;
				if (!(g->data_direction & 2u))
					g->gem_port_is_omci = g->gem_port_is_mc = 0;
			}
		g->encryption_enable = Q.gem_enc;
		break;
	}
	case OMCID_IOC_GPE_GEM_PORT_SET: {
		u32 i = 0;
		Q.gem_set = *(struct gpe_gem_port *)data;
		while (i < Q.n_gem_state && Q.gem_state[i].gem_port_id != Q.gem_set.gem_port_id)
			i++;
		if (i < ARRAY_LEN(Q.gem_state)) {
			Q.gem_state[i] = Q.gem_set;
			if (i == Q.n_gem_state)
				Q.n_gem_state++;
		}
		break;
	}
	case OMCID_IOC_GPE_GEM_PORT_ADD:
		((struct gpe_gem_port *)data)->gem_port_index = Q.add_gpix;
		break;
	default:
		break;
	}
	return 0;
}

static void qs_ctx(struct omci_ctx *ctx, struct mib *mib, struct cap *cap)
{
	mib_init(mib);
	cap_ctx(ctx, mib, cap);
	cap->fake = true;
	ctx->dev_issue = qs_issue;
	memset(&Q, 0, sizeof Q);
	Q.gem_blk_len = 48;
	Q.absent_gem = 0xffffffffu;
	Q.next_meter = 5;
	for (u32 i = 0; i < 32; i++) {
		Q.tcont[i].tcont_idx = i;
		Q.tcont[i].alloc_id = 0xff;
	}
}

static u32 qs_count(u32 cmd)
{
	u32 k = 0;
	for (u32 i = 0; i < Q.n; i++)
		k += Q.cmd[i] == cmd;
	return k;
}

static int qs_pos(u32 cmd, u32 nth)   /* position of the nth (0-based) issue of cmd, -1 if none */
{
	for (u32 i = 0; i < Q.n; i++)
		if (Q.cmd[i] == cmd && nth-- == 0)
			return (int)i;
	return -1;
}

static void qs_mark(struct cap *cap) { Q.n = 0; cap->n = cap->total = 0; }

/*@ the template's traffic management option = tm: the ONU-G's attribute 4 as a MIB build gives it, and the option the module runs
 * (the init latches it from there: OMCID-FIX(tm mode own), W1164) */
static void set_tm(struct mib *mib, u8 tm)
{
	struct me *g = mib_me_find(mib, 256, 0);
	g->data[26] = tm;
	omcid_onu_g_init(mib, g);
}
static void set_scale(struct mib *mib, u16 s) { set_be16(mib_me_find(mib, 257, 0)->data + 40, s); }

/* the MIB-build path of a template ME (stock2 me_init -> me_data_write -> me_update with is_initialized false) */
static enum omci_result mk_me(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, const u8 *d, u32 len)
{
	struct me *m = mib_me_create(mib, cls, inst, NULL);
	if (!m)
		return OMCI_MR_PROC_ERR;
	memcpy(m->data, d, len);
	return m->cls->update(ctx, mib, m);
}


/* ME 277 record: the stock2 alu_*_8q.ini template's values unless overridden */
static void pq_data(u8 *d, u32 related, u16 sched, u8 weight, u8 dpcm)
{
	static const u8 thr[8] = { 0x05, 0x55, 0x0a, 0xab, 0x02, 0xaa, 0x05, 0x55 };
	memset(d, 0, 38);
	d[0] = 1;
	set_be16(d + 5, 60000); set_be16(d + 7, 0xffff);
	set_be32(d + 9, related);
	set_be16(d + 13, sched);
	d[15] = weight;
	set_be16(d + 16, 1);
	set_be16(d + 22, 0xffff); set_be16(d + 24, 0xffff);
	memcpy(d + 26, thr, 8);
	d[36] = 15;
	d[37] = dpcm;
}

static void ts_data(u8 *d, u16 tcont, u16 sched, u8 policy, u8 weight)
{
	set_be16(d, tcont); set_be16(d + 2, sched); d[4] = policy; d[5] = weight;
}

static void td_content(u8 *c, u32 cir, u32 pir, u32 cbs, u32 pbs, u8 color, u8 icm, u8 ecm, u8 mtype)
{
	set_be32(c, cir); set_be32(c + 4, pir); set_be32(c + 8, cbs); set_be32(c + 12, pbs);
	c[16] = color; c[17] = icm; c[18] = ecm; c[19] = mtype;
}

static void ctp_content(u8 *c, u16 port, u16 tcont, u8 dir, u16 tm_us, u16 td_us, u16 pq_ds, u16 td_ds)
{
	set_be16(c, port); set_be16(c + 2, tcont); c[4] = dir; set_be16(c + 5, tm_us); set_be16(c + 7, td_us);
	set_be16(c + 9, pq_ds); set_be16(c + 11, td_ds);
}

/* ================================================================================ 280 Traffic descriptor ===== */
static void t_qos_td(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[24];
	struct omci_msg r;
	struct omci_qos_td td;
	u32 idx = 99;

	qs_ctx(&ctx, &mib, &cap);
	td_content(c, 1000000, 2000000, 3000, 4000, 1, 2, 3, 2);
	qs_mark(&cap);
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_CREATE, 280, 1, c, 20, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "280 Create -> result 0");
	expect(Q.n == 0, "280 Create with nothing attached issues no ioctl (stock2 @0x44209c)");
	expect(omci_map_index_get(&ctx, OMCI_MAP_TRAFFDESCR, 1, &idx) == OMCI_API_SUCCESS && idx == 0, "280: TD 1 -> index 0");
	expect(omci_api_traffic_descriptor_get(&ctx, 0, &td) == 0 && td.valid == 1 && td.cir == 1000000 &&
	       td.pir == 2000000 && td.cbs == 3000 && td.pbs == 4000 && td.color_mode == 1 && td.meter_type == 2,
	       "280: TD record = {valid, cir, pir, cbs, pbs, color mode, meter type}");

	/*@ the 7.5.1 range check (@0x44211a): pbs / cbs <= 0xfffff, pir / cir <= 312500000 — a failure removes the Create */
	td_content(c, 1000, 1000, 0, 0x100000, 0, 0, 0, 0);
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_CREATE, 280, 2, c, 20, rsp, &r) == 0 && r.content[0] == OMCI_MR_PROC_ERR &&
	       !mib_me_find(&mib, 280, 2) && omci_map_index_get(&ctx, OMCI_MAP_TRAFFDESCR, 2, &idx) == OMCI_API_NOT_FOUND,
	       "280: PBS 0x100000 -> processing error, no instance, no map (stock2 @0x44211e)");
	td_content(c, 1000, 1000, 0x100000, 0, 0, 0, 0, 0);
	expect(xfer(&ctx, &mib, 3, OMCI_ACT_CREATE, 280, 2, c, 20, rsp, &r) == 0 && r.content[0] == OMCI_MR_PROC_ERR,
	       "280: CBS 0x100000 -> processing error");
	td_content(c, 1000, 312500001u, 0, 0, 0, 0, 0, 0);
	expect(xfer(&ctx, &mib, 4, OMCI_ACT_CREATE, 280, 2, c, 20, rsp, &r) == 0 && r.content[0] == OMCI_MR_PROC_ERR,
	       "280: PIR 312500001 -> processing error");
	td_content(c, 312500001u, 1000, 0, 0, 0, 0, 0, 0);
	expect(xfer(&ctx, &mib, 5, OMCI_ACT_CREATE, 280, 2, c, 20, rsp, &r) == 0 && r.content[0] == OMCI_MR_PROC_ERR,
	       "280: CIR 312500001 -> processing error");
	td_content(c, 312500000u, 312500000u, 0xfffff, 0xfffff, 0, 0, 0, 0);
	expect(xfer(&ctx, &mib, 6, OMCI_ACT_CREATE, 280, 2, c, 20, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "280: every bound exactly at its maximum -> accepted");

	/*@ IOP 0x10 (@0x4242a0): CIR / PIR x125 before the api — the owner's mask (W1457 UC: an owner's bit wins over the line,
	 * here over TD 2's 312,500,000, which tells bytes per second) */
	ctx.iop_mask = 0x10;
	ctx.iop_by = OMCID_IOP_BY_OWNER;
	td_content(c, 1000, 2000, 0, 0, 0, 0, 0, 0);
	expect(xfer(&ctx, &mib, 7, OMCI_ACT_CREATE, 280, 3, c, 20, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       omci_map_index_get(&ctx, OMCI_MAP_TRAFFDESCR, 3, &idx) == 0 &&
	       omci_api_traffic_descriptor_get(&ctx, idx, &td) == 0 && td.cir == 125000 && td.pir == 250000,
	       "280: IOP mask 0x10 -> CIR/PIR x125 (kbit/s -> bytes/s)");
	ctx.iop_mask = 0;

	/* the map range 0..32 (stock2 mapper table type 24): 33 TDs fit, the 34th cannot be mapped */
	for (u16 i = 10; i < 40; i++) {
		td_content(c, 1, 1, 0, 0, 0, 0, 0, 0);
		(void)xfer(&ctx, &mib, 8, OMCI_ACT_CREATE, 280, i, c, 20, rsp, &r);
	}
	expect(omci_map_index_get(&ctx, OMCI_MAP_TRAFFDESCR, 39, &idx) == 0 && idx == 32, "280: the 33rd TD gets index 32");
	td_content(c, 1, 1, 0, 0, 0, 0, 0, 0);
	expect(xfer(&ctx, &mib, 9, OMCI_ACT_CREATE, 280, 40, c, 20, rsp, &r) == 0 && r.content[0] == OMCI_MR_PROC_ERR,
	       "280: a 34th TD -> 'can't map' (index range 0..0x20)");

	/* Delete: the record invalid, the map entry gone */
	expect(xfer(&ctx, &mib, 10, OMCI_ACT_DELETE, 280, 1, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       omci_map_index_get(&ctx, OMCI_MAP_TRAFFDESCR, 1, &idx) == OMCI_API_NOT_FOUND &&
	       omci_api_traffic_descriptor_get(&ctx, 0, &td) == 0 && td.valid == 0, "280 Delete: map removed, record invalid");
}
OMCID_UTEST(t_qos_td);

/*@ ============================================ the unit of the OLT's descriptors (W1457 UC, TASKS #835) ===== */
/*@ THE RULE on every session of port_scoping/a4_specs/W1457_parts/UC.md §1 that carries a limit (the values as the OLT sent
 * them; the OLT maker as OLT-G named it, `known` false where the report masks it); a row per kind where many sessions share
 * one (the household's 28 runs + its own ONT, the PTIN and FiberHome OLTs' zeros) */
static void t_qos_td_unit_rule(void)
{
	static const struct {
		const char *s;
		bool known;
		const char *olt;
		u8 omcc;
		const char *onu;
		u32 largest;
		bool kbit;
		u8 why;
	} R[] = {
		{ "2026-11-26_r678_ds8_upload (measured 10.28 Mbit/s; x125 restored the plan)", true, "HWTC", 0x80, "HWTC", 1342177u, true,
		  OMCID_TDU_WHY_HUAWEI_KBIT },
		{ "2026-12-06_r696_ds8_upload", true, "HWTC", 0x80, "HWTC", 1342177u, true, OMCID_TDU_WHY_HUAWEI_KBIT },
		{ "2026-12-06_r696_sa_huawei_c (measured 4 Mbit/s)", true, "HWTC", 0x80, "HWTC", 512000u, true, OMCID_TDU_WHY_HUAWEI_KBIT },
		{ "2026-11-26_r682_ds8_omcc160 (0x85: x125 of r678's)", true, "HWTC", 0x85, "HWTC", 167772125u, false, OMCID_TDU_WHY_TOO_LARGE },
		{ "2026-12-06_r696_sa_huawei_b (0xA0: x125 of _c's)", true, "HWTC", 0xA0, "HWTC", 64000000u, false, OMCID_TDU_WHY_TOO_LARGE },
		{ "household: its own PTIN ONT and the trials ptin_trial2 / 3 (0x80)", true, "HWTC", 0x80, "PTIN", 125000000u, false,
		  OMCID_TDU_WHY_TOO_LARGE },
		{ "household, PTIN at 0x80 before its descriptor: bytes/s by the vendor", true, "HWTC", 0x80, "PTIN", 0, false,
		  OMCID_TDU_WHY_HUAWEI_VENDOR },
		{ "household trial E5, 2026-12-06 (hwtc_eg8010hv6, uci OMCC 128): 1,000,000 = the PTIN-presented 125,000,000 / 125",
		  true, "HWTC", 0x80, "HWTC", 1000000u, true, OMCID_TDU_WHY_HUAWEI_KBIT },
		{ "another ONT vendor at 0x80 with small limits: bytes/s, recorded for PTIN on one OLT only", true, "HWTC", 0x80, "SCOM",
		  512000u, false, OMCID_TDU_WHY_HUAWEI_VENDOR },
		{ "laz at 0x82 (no ME 280 recorded): OPEN, the standard's unit", true, "HWTC", 0x82, "HWTC", 1342177u, false,
		  OMCID_TDU_WHY_HUAWEI_OMCC_OPEN },
		{ "a Huawei OLT at 0xA2 (never recorded): OPEN", true, "HWTC", 0xA2, "HWTC", 8000u, false, OMCID_TDU_WHY_HUAWEI_OMCC_OPEN },
		{ "household: r605 + 28 runs (SPGA, 0xA0) and own_trial1", true, "HWTC", 0xA0, "SPGA", 125000000u, false,
		  OMCID_TDU_WHY_TOO_LARGE },
		{ "a Huawei OLT at 0xA0 before any descriptor", true, "HWTC", 0xA0, "HWTC", 0, false, OMCID_TDU_WHY_HUAWEI_OMCC },
		{ "2026-11-14_r682_ben_dt (OLT masked)", false, "    ", 0xA0, "????", 167772125u, false, OMCID_TDU_WHY_TOO_LARGE },
		{ "2026-11-15_r682_gbember_vivo / _b (OLT masked)", false, "    ", 0xA0, "MSTC", 167772125u, false, OMCID_TDU_WHY_TOO_LARGE },
		{ "MEO on ALCL: r660 x3, r674_ab", true, "ALCL", 0xA0, "????", 125000000u, false, OMCID_TDU_WHY_TOO_LARGE },
		{ "kytech / tersine r682, kytechngaming r696 (ALCL)", true, "ALCL", 0xA0, "????", 7360000u, false, OMCID_TDU_WHY_TOO_LARGE },
		{ "an ALCL OLT's small limit (MEO's 8,000)", true, "ALCL", 0xA0, "????", 8000u, false, OMCID_TDU_WHY_OTHER_OLT },
		{ "PTIN OLT: jpatriarca x4, notjones x3 (zeros)", true, "PTIN", 0x86, "????", 0, false, OMCID_TDU_WHY_OTHER_OLT },
		{ "FiberHome OLT: daniil_fh x5 (zeros)", true, "FHTT", 0x80, "FHTT", 0, false, OMCID_TDU_WHY_OTHER_OLT },
		{ "edge: 2,500,000 can be kbit/s", true, "HWTC", 0x80, "HWTC", 2500000u, true, OMCID_TDU_WHY_HUAWEI_KBIT },
		{ "edge: 2,500,001 cannot", true, "HWTC", 0x80, "HWTC", 2500001u, false, OMCID_TDU_WHY_TOO_LARGE },
		{ "no OLT named, a small limit: nothing tells", false, "    ", 0x80, "HWTC", 1342177u, false, OMCID_TDU_WHY_DEFAULT },
	};
	for (u32 i = 0; i < ARRAY_LEN(R); i++) {
		u8 why = 0xff;
		bool k = omcid_td_unit_rule(R[i].known, (const u8 *)R[i].olt, R[i].omcc, (const u8 *)R[i].onu, R[i].largest, &why);
		char t[320];
		snprintf(t, sizeof t, "td unit rule: %s [%s] -> %s (%s)", R[i].s, R[i].onu, R[i].kbit ? "kbit/s" : "bytes/s",
			 omcid_td_unit_why_name(R[i].why));
		expect(k == R[i].kbit && why == R[i].why, t);
	}
}
OMCID_UTEST(t_qos_td_unit_rule);

/* one line's provisioning as the recordings hold it (OLT-G, the descriptor, its GEM port under option 2: the upstream meter)
 * — the US meter's CIR / PIR as programmed (bytes per second), 0xffffffff when no meter was programmed */
struct tdu_line { const char *olt; u8 omcc; const char *onu; u32 cir, pir; };
/* the OLT-G row names vendor (the template's ME 131 in the daemon; the test MIB has none until created) */
static void tdu_olt_g(struct mib *mib, const char *vendor)
{
	struct me *g = mib_me_find(mib, 131, 0);
	if (!g)
		g = mib_me_create(mib, 131, 0, NULL);
	if (g)
		memcpy(g->data, vendor, 4);
}
static u32 tdu_replay(const struct tdu_line *k, u8 iop_by, u32 iop_mask, u32 *cir, struct omcid_td_unit *u)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[24], d[40];
	struct omci_msg r;
	u32 usm = 0;
	qs_ctx(&ctx, &mib, &cap);
	set_tm(&mib, 2);
	memcpy(mib_me_find(&mib, 256, 0)->data, k->onu, 4);
	if (k->olt)
		tdu_olt_g(&mib, k->olt);              /* the OLT-G Set's attribute 1 (before every descriptor: every recording) */
	omcid_omcc_set(&ctx, k->omcc);
	ctx.iop_by = iop_by;
	ctx.iop_mask = iop_mask;
	(void)mib_me_create(&mib, 262, 0x8001, NULL);
	(void)mib_me_create(&mib, 277, 0x8001, NULL);
	pq_data(d, 0x80010000u, 0, 0, 0);
	(void)mk_me(&ctx, &mib, 277, 0x8008, d, 38);
	td_content(c, k->cir, k->pir, 0, 0, 0, 0, 0, 0);
	(void)xfer(&ctx, &mib, 1, OMCI_ACT_CREATE, 280, 1, c, 20, rsp, &r);
	Q.absent_gem = 0x181;
	Q.add_gpix = 7;
	ctp_content(c, 0x181, 0x8001, 3, 0x8001, 1, 0x0080, 0);
	(void)xfer(&ctx, &mib, 2, OMCI_ACT_CREATE, 268, 2, c, 13, rsp, &r);
	*u = *omcid_td_unit_now();
	omcid_omcc_set(&ctx, 0xA0);
	if (omci_qos_map_index_get(&ctx, QOS_MAP_US_METER, 2, &usm) != 0 || usm >= ARRAY_LEN(Q.meter))
		return 0xffffffffu;
	*cir = Q.meter[usm].cir;
	return Q.meter[usm].pir;
}

/* THE REPLAYS: the three lines the cap was seen on, plus the household (which must not move) — the upload meter BEFORE (r696:
 * read as bytes per second, as -i 0 did) and AFTER (the engine's choice) */
static void t_qos_td_unit_replay(void)
{
	static const struct { const char *s; struct tdu_line l; u32 b_cir, b_pir, a_cir, a_pir; u8 why; } R[] = {
		{ "ds8 r696 (HWTC 0x80): 10.7 Mbit/s -> 1342 Mbit/s", { "HWTC", 0x80, "HWTC", 1342177u, 1342177u },
		  1342177u, 1342177u, 167772125u, 167772125u, OMCID_TDU_WHY_HUAWEI_KBIT },
		{ "Saudi line r696 at 128 (HWTC 0x80): 4.1 Mbit/s -> 512 Mbit/s", { "HWTC", 0x80, "HWTC", 8192u, 512000u },
		  8192u, 512000u, 1024000u, 64000000u, OMCID_TDU_WHY_HUAWEI_KBIT },
		{ "Saudi line r696 at 160 (HWTC 0xA0): unchanged 512 Mbit/s", { "HWTC", 0xA0, "HWTC", 1024000u, 64000000u },
		  1024000u, 64000000u, 1024000u, 64000000u, OMCID_TDU_WHY_TOO_LARGE },
		{ "ds8 r682 at 0x85: unchanged 1342 Mbit/s", { "HWTC", 0x85, "HWTC", 167772125u, 167772125u },
		  167772125u, 167772125u, 167772125u, 167772125u, OMCID_TDU_WHY_TOO_LARGE },
		{ "household (PTIN 0x80): unchanged 1000 Mbit/s", { "HWTC", 0x80, "PTIN", 125000000u, 125000000u },
		  125000000u, 125000000u, 125000000u, 125000000u, OMCID_TDU_WHY_TOO_LARGE },
		{ "household trial E5 (HWTC 0x80): 8 Mbit/s -> 1000 Mbit/s", { "HWTC", 0x80, "HWTC", 1000000u, 1000000u },
		  1000000u, 1000000u, 125000000u, 125000000u, OMCID_TDU_WHY_HUAWEI_KBIT },
	};
	for (u32 i = 0; i < ARRAY_LEN(R); i++) {
		struct omcid_td_unit u;
		u32 bc = 0, ac = 0, bp, ap;
		char t[200];
		struct tdu_line r696 = R[i].l;
		r696.olt = NULL;   /* r696: -i 0 and no rule — what it programmed is the unit nothing decides (bytes per second) */
		bp = tdu_replay(&r696, OMCID_IOP_BY_NONE, 0, &bc, &u);
		ap = tdu_replay(&R[i].l, OMCID_IOP_BY_NONE, 0, &ac, &u);
		snprintf(t, sizeof t, "td unit replay: %s (meter PIR %u -> %u B/s)", R[i].s, bp, ap);
		expect(bc == R[i].b_cir && bp == R[i].b_pir && ac == R[i].a_cir && ap == R[i].a_pir && u.by == OMCID_TDU_BY_LINE &&
		       u.why == R[i].why, t);
	}
}
OMCID_UTEST(t_qos_td_unit_replay);

/* THE PRECEDENCE: the owner's bit > what the line shows > the model's bit > G.988's bytes; and a change re-programs at once */
static void t_qos_td_unit_precedence(void)
{
	static const struct tdu_line kb = { "HWTC", 0x80, "HWTC", 8192u, 512000u }, home = { "HWTC", 0x80, "PTIN", 125000000u, 125000000u },
		alcl = { "ALCL", 0xA0, "ALCL", 8000u, 52500u }, none = { NULL, 0x80, "HWTC", 8192u, 512000u };
	struct omcid_td_unit u;
	u32 c = 0, p;
	char t[160];
	p = tdu_replay(&kb, OMCID_IOP_BY_OWNER, 0x08u, &c, &u);
	expect(p == 64000000u && u.by == OMCID_TDU_BY_LINE && u.kbit,
	       "td unit: an owner's mask without 0x10 (another switch) states nothing about the unit: the line's kbit/s");
	p = tdu_replay(&home, OMCID_IOP_BY_OWNER, 0x10u, &c, &u);
	expect(p == 0xffffffffu && u.by == OMCID_TDU_BY_OWNER && u.kbit,
	       "td unit: the owner's 0x10 wins over bytes/s too — the household's 125,000,000 x125 is then refused (no meter)");
	p = tdu_replay(&kb, OMCID_IOP_BY_NONE, 0, &c, &u);
	expect(p == 64000000u && u.by == OMCID_TDU_BY_LINE && u.kbit, "td unit: nothing stated, the line shows kbit/s");
	p = tdu_replay(&none, OMCID_IOP_BY_MODEL, 0x10u, &c, &u);
	expect(p == 64000000u && u.by == OMCID_TDU_BY_MODEL && u.kbit, "td unit: no OLT named: the model's 0x10");
	p = tdu_replay(&alcl, OMCID_IOP_BY_MODEL, 0x10u, &c, &u);
	expect(p == 52500u && u.by == OMCID_TDU_BY_LINE && !u.kbit && u.why == OMCID_TDU_WHY_OTHER_OLT,
	       "td unit: the line (an ALCL OLT) over the model's 0x10");
	p = tdu_replay(&none, OMCID_IOP_BY_NONE, 0, &c, &u);
	expect(p == 512000u && u.by == OMCID_TDU_BY_DEFAULT && !u.kbit, "td unit: nothing tells: G.988's bytes per second");
	omcid_td_unit_text(&u, t, sizeof t);
	expect(strstr(t, "not named itself") != NULL, "td unit: the default's reason in words");

	/* a change of the unit re-programs the descriptors already attached (the OLT names itself after them) */
	{
		struct mib mib;
		struct omci_ctx ctx;
		static struct cap cap;
		u8 rsp[OMCI_FRAME_MAX], cc[24], d[40];
		struct omci_msg r;
		u32 usm = 0;
		qs_ctx(&ctx, &mib, &cap);
		set_tm(&mib, 2);
		memcpy(mib_me_find(&mib, 256, 0)->data, "HWTC", 4);
		omcid_omcc_set(&ctx, 0x80);
		(void)mib_me_create(&mib, 262, 0x8001, NULL);
		(void)mib_me_create(&mib, 277, 0x8001, NULL);
		pq_data(d, 0x80010000u, 0, 0, 0);
		(void)mk_me(&ctx, &mib, 277, 0x8008, d, 38);
		td_content(cc, 8192u, 512000u, 0, 0, 0, 0, 0, 0);
		(void)xfer(&ctx, &mib, 1, OMCI_ACT_CREATE, 280, 1, cc, 20, rsp, &r);
		Q.absent_gem = 0x181;
		Q.add_gpix = 7;
		ctp_content(cc, 0x181, 0x8001, 3, 0x8001, 1, 0x0080, 0);
		(void)xfer(&ctx, &mib, 2, OMCI_ACT_CREATE, 268, 2, cc, 13, rsp, &r);
		(void)omci_qos_map_index_get(&ctx, QOS_MAP_US_METER, 2, &usm);
		expect(usm < ARRAY_LEN(Q.meter) && Q.meter[usm].pir == 512000u && !omcid_td_unit_now()->kbit,
		       "td unit: before the OLT names itself: bytes/s");
		tdu_olt_g(&mib, "HWTC");
		omcid_td_unit_refresh(&ctx, &mib);
		expect(usm < ARRAY_LEN(Q.meter) && Q.meter[usm].pir == 64000000u && Q.meter[usm].cir == 1024000u &&
		       omcid_td_unit_now()->kbit, "td unit: the OLT-G names Huawei: the attached meter re-programmed x125 at once");
		td_content(cc, 125000000u, 125000000u, 0, 0, 0, 0, 0, 0);
		(void)xfer(&ctx, &mib, 3, OMCI_ACT_CREATE, 280, 2, cc, 20, rsp, &r);
		expect(r.content[0] == OMCI_MR_OK && usm < ARRAY_LEN(Q.meter) && Q.meter[usm].pir == 512000u && !omcid_td_unit_now()->kbit &&
		       omcid_td_unit_now()->why == OMCID_TDU_WHY_TOO_LARGE,
		       "td unit: a descriptor no kbit/s rate can be: bytes/s, the first one re-programmed back");
		omcid_omcc_set(&ctx, 0xA0);
		mib_reset(&mib);
		omcid_td_unit_refresh(&ctx, &mib);   /* (the next test starts from bytes/s) */
	}
}
OMCID_UTEST(t_qos_td_unit_precedence);

/* ================================================================================ 278 Traffic scheduler ====== */
static void t_qos_sched(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 d[8], rsp[OMCI_FRAME_MAX], c[8];
	struct omci_msg r;
	u32 tbs = 99;
	u16 exec;

	qs_ctx(&ctx, &mib, &cap);
	Q.sched_level = 2;
	/* T-CONT-connected (template line `278 0xff00 0x8000 0x0000 0x00 0x00`) */
	ts_data(d, 0x8000, 0, 1, 0);
	qs_mark(&cap);
	expect(mk_me(&ctx, &mib, 278, 0xff00, d, 6) == OMCI_MR_OK, "278 0xff00 (T-CONT 0x8000) created");
	expect(Q.n == 3 && Q.cmd[0] == OMCID_IOC_GPE_SCHED_GET && Q.cmd[1] == OMCID_IOC_GPE_SCHED_CREATE &&
	       Q.cmd[2] == OMCID_IOC_GPE_EGRESS_PORT_ENABLE, "278 T-CONT: SCHEDULER_GET, SCHEDULER_CREATE, EGRESS_PORT_ENABLE");
	expect(((const struct gpe_sched_create *)cap.ev[0].buf)->index == 93, "278: the connected scheduler = 93 + epn 0");
	expect(Q.sched_last.index == 0 && Q.sched_last.scheduler_id == 0xff00 && Q.sched_last.connected_scheduler_index == 93 &&
	       Q.sched_last.level == 3 && Q.sched_last.use_regular == 0 && Q.sched_last.use_tcont == 0 &&
	       Q.sched_last.scheduler_policy == 1 && Q.sched_last.priority_weight == 0 && Q.sched_last.port_idx == 0,
	       "278 T-CONT: {index me&0xff, id, connected 93, level = connected + 1, policy, weight}");
	expect(Q.last_u32[0x62] == 0, "278 T-CONT: EGRESS_PORT_ENABLE {epn 0}");

	/* parent scheduler */
	ts_data(d, 0, 0xff00, 2, 9);
	qs_mark(&cap);
	expect(mk_me(&ctx, &mib, 278, 0xff01, d, 6) == OMCI_MR_OK && Q.n == 2 &&
	       ((const struct gpe_sched_create *)cap.ev[0].buf)->index == 0 && Q.sched_last.connected_scheduler_index == 0 &&
	       Q.sched_last.priority_weight == 9, "278 under 0xff00: SCHEDULER_GET {0}, CREATE connected 0, no port enable");

	/* regular 0x43: the DS shaper (key 128, input 0x218) */
	ts_data(d, 0, 0, 0, 0);
	qs_mark(&cap);
	expect(mk_me(&ctx, &mib, 278, 0xff43, d, 6) == OMCI_MR_OK && Q.n == 2 && Q.cmd[0] == OMCID_IOC_GPE_SCHED_CREATE &&
	       Q.cmd[1] == OMCID_IOC_GPE_TBS_CREATE, "278 0xff43: CREATE then TOKEN_BUCKET_SHAPER_CREATE");
	expect(Q.sched_last.use_regular == 1 && Q.sched_last.port_idx == 0x43 && Q.sched_last.index == 0x43 &&
	       Q.tbs_create_last.tbs_scheduler_block_input == 0x218 &&
	       omci_qos_map_index_get(&ctx, QOS_MAP_PQ_TBS, 128, &tbs) == 0 && tbs == Q.tbs_create_last.index,
	       "278 0xff43: regular, port 0x43, shaper {mapped index, 0x218}");
	qs_mark(&cap);
	expect(mk_me(&ctx, &mib, 278, 0xff42, d, 6) == OMCI_MR_OK && Q.n == 1, "278 0xff42: regular, no shaper");

	/* failures: CREATE fails -> SCHEDULER_DELETE; GET fails -> nothing created, nothing deleted */
	qs_mark(&cap);
	Q.fail_cmd = OMCID_IOC_GPE_SCHED_CREATE; Q.fail_left = 1;
	expect(mk_me(&ctx, &mib, 278, 0xff10, d, 6) == OMCI_MR_PROC_ERR && Q.n == 2 &&
	       Q.cmd[1] == OMCID_IOC_GPE_SCHED_DELETE && Q.last_u32[0x20] == 0x10, "278: a failed CREATE is undone (DELETE {0x10})");
	ts_data(d, 0x8001, 0, 0, 0);
	qs_mark(&cap);
	Q.fail_cmd = OMCID_IOC_GPE_SCHED_GET; Q.fail_left = 1;
	expect(mk_me(&ctx, &mib, 278, 0xff11, d, 6) == OMCI_MR_PROC_ERR && Q.n == 1,
	       "278: a failed SCHEDULER_GET returns before any create / delete");

	/* Set weight -> CFG_GET + CFG_SET */
	set_be16(c, 0x1000); c[2] = 7;
	qs_mark(&cap);
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_SET, 278, 0xff00, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       Q.n == 2 && Q.cmd[0] == OMCID_IOC_GPE_SCHED_CFG_GET && Q.cmd[1] == OMCID_IOC_GPE_SCHED_CFG_SET &&
	       Q.schedcfg[0].weight == 7, "278 Set weight: SCHEDULER_CFG_GET {0} + CFG_SET weight 7");

	/*@ validate (@0x4245b8) */
	ts_data(d, 0x8005, 0xff09, 0, 0);
	exec = 0;
	expect(mib_me_find(&mib, 278, 0xff00)->cls->validate(&mib, NULL, d, &exec) == OMCI_MR_OK && exec == 0xC000,
	       "278 validate: unknown T-CONT -> attr 1, unknown scheduler -> attr 2");
	(void)mib_me_create(&mib, 262, 0x8005, NULL);
	ts_data(d, 0x8005, 0xffff, 0, 0);
	exec = 0;
	expect(mib_me_find(&mib, 278, 0xff00)->cls->validate(&mib, NULL, d, &exec) == OMCI_MR_OK && exec == 0,
	       "278 validate: a known T-CONT and a null (0xffff) scheduler pass");

	/*@ shutdown (@0x424664 -> destroy @0x4427a4) */
	qs_mark(&cap);
	expect(omcid_qos_me_shutdown(&ctx, &mib, mib_me_find(&mib, 278, 0xff43)) == OMCI_MR_OK && Q.n == 2 &&
	       Q.cmd[0] == OMCID_IOC_GPE_TBS_DELETE && Q.tbs_delete_last.tbs_scheduler_block_input == 0x218 &&
	       Q.cmd[1] == OMCID_IOC_GPE_SCHED_DELETE && Q.last_u32[0x20] == 0x43, "278 0xff43 shutdown: shaper, then scheduler");
	qs_mark(&cap);
	expect(omcid_qos_me_shutdown(&ctx, &mib, mib_me_find(&mib, 278, 0xff00)) == OMCI_MR_OK && Q.n == 1 &&
	       Q.last_u32[0x20] == 0, "278 0xff00 shutdown: only SCHEDULER_DELETE {0}");
}
OMCID_UTEST(t_qos_sched);

/* ============================================================================ 277 Priority queue (US) ======= */
static void t_qos_pq_us(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 d[40], rsp[OMCI_FRAME_MAX], c[8];
	struct omci_msg r;
	u32 tbs = 99;
	const struct gpe_equeue_cfg *q;

	qs_ctx(&ctx, &mib, &cap);
	set_scale(&mib, 48);                   /* every stock2 template's ONU2-G scale factor */
	Q.eq[0].sbin_enable = 1; Q.eq[0].size = 777; Q.eq[0].drop_threshold_red = 55;
	memset(ctx.api.color_marking_ds, 9, sizeof ctx.api.color_marking_ds);
	pq_data(d, 0x80000000u, 0xff00, 3, 1);
	qs_mark(&cap);
	expect(mk_me(&ctx, &mib, 277, 0x8000, d, 38) == OMCI_MR_OK, "277 0x8000 (US) created");
	expect(Q.n == 4 && Q.cmd[0] == OMCID_IOC_GPE_EQUEUE_CREATE && Q.cmd[1] == OMCID_IOC_GPE_EQUEUE_CFG_GET &&
	       Q.cmd[2] == OMCID_IOC_GPE_EQUEUE_CFG_SET && Q.cmd[3] == OMCID_IOC_GPE_TBS_CREATE,
	       "277 US create: EQUEUE_CREATE, CFG_GET, CFG_SET, TBS_CREATE (no GPE_CFG_GET: the scale is ONU2-G's)");
	expect(Q.eqc[0].index == 0 && Q.eqc[0].egress_port_number == 0 && Q.eqc[0].scheduler_input == 0,
	       "277 US: EQUEUE_CREATE {index 0, egress = T-CONT 0x8000 & 0xff, input = (0xff00 & 0x7f) * 8 + 0}");
	q = &Q.eq[0];
	expect(q->enable == 1 && q->weight == 3 && q->wred_enable == 1 && q->avg_weight == 3 && q->reservation_threshold == 40,
	       "277 US CFG_SET: enable, weight, wred_enable 1, w_q 15 -> 3, reservation 40");
	expect(q->sbin_enable == 1 && q->size == 777 && q->drop_threshold_red == 55,
	       "277 US CFG_SET: sbin_enable / size / red threshold keep the driver's values");
	expect(q->drop_threshold_green_min == (0x555u * 48 >> 9) && q->drop_threshold_green_max == (0xaabu * 48 >> 9) &&
	       q->drop_threshold_yellow_min == (0x2aau * 48 >> 9) && q->drop_threshold_yellow_max == (0x555u * 48 >> 9),
	       "277 US CFG_SET: thresholds = OMCI value * scale 48 >> 9");
	expect(q->drop_probability_green == 0 && q->coloring_mode == 1, "277 US CFG_SET: max_p 0 -> 0, coloring = dpcm 1");
	expect(omci_qos_map_index_get(&ctx, QOS_MAP_PQ_TBS, 0x8000, &tbs) == 0 && tbs == 0 &&
	       Q.tbs_create_last.index == 0 && Q.tbs_create_last.tbs_scheduler_block_input == 0, "277 US: shaper 0 mapped + created");
	expect(ctx.api.color_marking_us[0] == 1 && ctx.api.color_marking_us[3] == 1 && ctx.api.color_marking_ds[0] == 9,
	       "277 US create: the dpcm refresh sets the US marking of LAN 0-3 only");

	/* a probability + the w_q pass-through */
	pq_data(d, 0x80000001u, 0xff00, 0, 0);
	d[34] = 200; d[35] = 7; d[36] = 9;
	qs_mark(&cap);
	expect(mk_me(&ctx, &mib, 277, 0x8001, d, 38) == OMCI_MR_OK && Q.eqc[1].scheduler_input == 1 &&
	       Q.eq[1].drop_probability_green == 200u * 16 + ((15 * 200 + 255) >> 8) &&
	       Q.eq[1].drop_probability_yellow == 7u * 16 + ((15 * 7 + 255) >> 8) && Q.eq[1].avg_weight == 9 &&
	       Q.tbs_create_last.index == 1 && Q.tbs_create_last.tbs_scheduler_block_input == 1,
	       "277 0x8001: leaf 1, drop probability p*16 + (15p+255)>>8, w_q 9 kept, shaper 1");
	expect(Q.eq[1].sbin_enable == 0, "277: sbin_enable is NOT forced to 1 (stock2 writes nothing at +8; 4.5.0-mod did)");

	/* scheduler pointer 0 on an upstream queue: sbid = 93 + T-CONT id */
	pq_data(d, 0x80000002u, 0, 4, 0);
	qs_mark(&cap);
	expect(mk_me(&ctx, &mib, 277, 0x8002, d, 38) == OMCI_MR_OK && Q.eqc[2].scheduler_input == ((93u + 0x8000u) & 0xffu) * 8 + 2,
	       "277 US, no scheduler: input = ((93 + 0x8000) & 0xff) * 8 + leaf");

	/* Set weight (attr 8): CFG_GET + CFG_SET, the marking untouched (attr 16 not in the mask) */
	memset(ctx.api.color_marking_us, 7, sizeof ctx.api.color_marking_us);
	set_be16(c, 0x0100); c[2] = 5;
	qs_mark(&cap);
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_SET, 277, 0x8000, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && Q.n == 2 &&
	       Q.cmd[0] == OMCID_IOC_GPE_EQUEUE_CFG_GET && Q.cmd[1] == OMCID_IOC_GPE_EQUEUE_CFG_SET && Q.eq[0].weight == 5 &&
	       ctx.api.color_marking_us[2] == 7, "277 Set weight 5: CFG_GET + CFG_SET, no marking refresh");
	/* Set attr 16 (mask 0x0001): the refresh */
	set_be16(c, 0x0001); c[2] = 2;
	(void)xfer(&ctx, &mib, 2, OMCI_ACT_SET, 277, 0x8000, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && ctx.api.color_marking_us[0] == 2 && ctx.api.color_marking_us[3] == 2 &&
	       Q.eq[0].coloring_mode == 2, "277 Set dpcm 2: US marking of LAN 0-3 = 2, coloring 2");
	/*@ scheduler pointer 0 forces weight 0 on update (@0x422b2a) */
	set_be16(c, 0x0100); c[2] = 9;
	(void)xfer(&ctx, &mib, 3, OMCI_ACT_SET, 277, 0x8002, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && Q.eq[2].weight == 0 && mib_me_find(&mib, 277, 0x8002)->data[15] == 0,
	       "277 Set weight 9 with scheduler ptr 0 -> weight 0 in the driver AND the stored data");
	/*@ the OMCC gate on the refresh (@0x422be0, mask 1020): OMCC 0x80 (bit 0) -> no refresh */
	ctx.omcc_mask = 1;
	set_be16(c, 0x0001); c[2] = 4;
	(void)xfer(&ctx, &mib, 4, OMCI_ACT_SET, 277, 0x8000, c, 3, rsp, &r);
	expect(ctx.api.color_marking_us[0] == 2, "277: OMCC 0x80 is outside mask 1020 -> no marking refresh");
	ctx.omcc_mask = 0;

	/*@ Get attrs 2 + 3: read from the driver (@0x440654), never stored */
	set_be16(c, 0x6000);
	qs_mark(&cap);
	expect(xfer(&ctx, &mib, 5, OMCI_ACT_GET, 277, 0x8000, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "277 Get attrs 2+3 -> result 0");
	{
		u32 m = Q.eq[0].drop_threshold_green_max, v = (m << 9) / 48;
		expect(get_be16(r.content + 3) == v && get_be16(r.content + 5) == v, "277 Get: both = largest threshold * 512 / scale");
	}
	/* stock2's Get core reads the WHOLE ME once per requested attribute (get_handle_helper 0x429aec -> me_data_read): both
	 * getters (attrs 2 and 3) each time — 2 attributes x 2 getters */
	expect(Q.n == 4 && Q.cmd[0] == OMCID_IOC_GPE_EQUEUE_CFG_GET && Q.cmd[1] == OMCID_IOC_GPE_EQUEUE_CFG_GET &&
	       Q.cmd[2] == OMCID_IOC_GPE_EQUEUE_CFG_GET && Q.cmd[3] == OMCID_IOC_GPE_EQUEUE_CFG_GET &&
	       get_be16(mib_me_find(&mib, 277, 0x8000)->data + 3) == 0, "277 Get: both getters per requested attribute; stored data untouched");
	set_be16(c, 0x0200);                     /*@ attr 7 (no getter of its own): one read, both getters (#375 readback) */
	qs_mark(&cap);
	expect(xfer(&ctx, &mib, 8, OMCI_ACT_GET, 277, 0x8000, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && Q.n == 2 &&
	       Q.cmd[0] == OMCID_IOC_GPE_EQUEUE_CFG_GET && Q.cmd[1] == OMCID_IOC_GPE_EQUEUE_CFG_GET,
	       "277 Get of attr 7: the two getters run anyway");
	/*@ OMCID-FIX(pq scale own): ONU2-G attribute 14 is what the OLT reads — 0 here (the ZTE OLT's write, 2026-11-11 / -17
	 * recordings) moves no unit: the getters scale by the module's own, and no GPE_CFG_GET */
	set_scale(&mib, 0);
	Q.gem_blk_len = 0;
	set_be16(c, 0x2000);
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 6, OMCI_ACT_GET, 277, 0x8000, c, 2, rsp, &r);
	expect(Q.n == 2 && qs_count(OMCID_IOC_GPE_CFG_GET) == 0 &&
	       get_be16(r.content + 3) == (Q.eq[0].drop_threshold_green_max << 9) / OMCID_PQ_SCALE_OWN,
	       "pq scale own: 277 Get under ONU2-G attribute 14 = 0 — the module's scale, no GPE_CFG_GET");
	/*@ stock2's fallback (@0x43ff34), kept for a MIB without ONU2-G: the driver's gem_blk_len, 48 when it reads 0 */
	expect(mib_me_delete(&mib, 257, 0) == OMCI_MR_OK && !mib_me_find(&mib, 257, 0), "277: ONU2-G removed from the MIB");
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 9, OMCI_ACT_GET, 277, 0x8000, c, 2, rsp, &r);
	expect(Q.n == 4 && Q.cmd[0] == OMCID_IOC_GPE_CFG_GET && get_be16(r.content + 3) == (Q.eq[0].drop_threshold_green_max << 9) / 48,
	       "277 Get with no ONU2-G: GPE_CFG_GET per getter, gem_blk_len 0 -> 48");
	Q.fail_cmd = OMCID_IOC_GPE_EQUEUE_CFG_GET; Q.fail_left = 1;
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 7, OMCI_ACT_GET, 277, 0x8000, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_ATTR_FAILED && get_be16(r.content + 1) == 0 && get_be16(r.content + 30) == 0x2000 && Q.n == 2,
	       "277 Get: a failed getter fails its attribute (9, mask 0, exec 0x2000); the pass stops at the error");

	/* shutdown: EQUEUE_GET, the shaper (input from the queue), EQUEUE_DELETE */
	qs_mark(&cap);
	expect(omcid_qos_me_shutdown(&ctx, &mib, mib_me_find(&mib, 277, 0x8001)) == OMCI_MR_OK && Q.n == 3 &&
	       Q.cmd[0] == OMCID_IOC_GPE_EQUEUE_GET && Q.cmd[1] == OMCID_IOC_GPE_TBS_DELETE &&
	       Q.tbs_delete_last.index == 1 && Q.tbs_delete_last.tbs_scheduler_block_input == 1 &&
	       Q.cmd[2] == OMCID_IOC_GPE_EQUEUE_DELETE && Q.last_u32[0x08] == 1, "277 shutdown: EQUEUE_GET, TBS_DELETE {1, 1}, EQUEUE_DELETE {1}");
}
OMCID_UTEST(t_qos_pq_us);

/*@ OMCID-FIX(pq scale own), W1427 V4 + the owner's decision (2026-11-20): a model's ONU2-G attribute 14 — 1 in the G-010G-R's
 * and the D-Link's texts and the MitraStar's row — is what the OLT reads; the engine's queues run in the module's own unit.
 * Until this change a template stating 1 programmed every threshold value * 1 >> 9 (0x555 -> 2: 48 times shallower) */
static void t_qos_pq_scale_own(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 d[40], rsp[OMCI_FRAME_MAX], c[4];
	struct omci_msg r;
	const struct gpe_equeue_cfg *q = &Q.eq[0];

	qs_ctx(&ctx, &mib, &cap);
	set_scale(&mib, 1);                       /* the model's 257 line / row */
	pq_data(d, 0x80000000u, 0xff00, 3, 1);
	qs_mark(&cap);
	expect(mk_me(&ctx, &mib, 277, 0x8000, d, 38) == OMCI_MR_OK && qs_count(OMCID_IOC_GPE_CFG_GET) == 0,
	       "pq scale own: 277 created under ONU2-G attribute 14 = 1, no GPE_CFG_GET");
	expect(q->drop_threshold_green_min == (0x555u * OMCID_PQ_SCALE_OWN >> 9) &&
	       q->drop_threshold_green_max == (0xaabu * OMCID_PQ_SCALE_OWN >> 9) &&
	       q->drop_threshold_yellow_min == (0x2aau * OMCID_PQ_SCALE_OWN >> 9) &&
	       q->drop_threshold_yellow_max == (0x555u * OMCID_PQ_SCALE_OWN >> 9) && OMCID_PQ_SCALE_OWN == 48u &&
	       q->drop_threshold_green_max != (0xaabu >> 9),
	       "pq scale own: thresholds = OMCI value * the module's 48 >> 9 under attribute 14 = 1 (never * 1)");
	set_be16(c, 0x0004);
	qs_mark(&cap);
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_GET, 257, 0, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 3) == 1 && Q.n == 0,
	       "pq scale own: a Get of ONU2-G attribute 14 answers the model's 1 (what the OLT reads), no driver call");
	set_be16(c, 0x6000);
	qs_mark(&cap);
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_GET, 277, 0x8000, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 3) == (q->drop_threshold_green_max << 9) / OMCID_PQ_SCALE_OWN,
	       "pq scale own: 277 Get attrs 2 + 3 read the driver's thresholds in the module's unit");
}
OMCID_UTEST(t_qos_pq_scale_own);

/*@ What the OLT RECEIVES under a model that states another scale (OMCID-FIX(pq scale own), ruled 2026-11-21 a declared
 * consequence of the owner's decision): ME 277 is engine-owned — its queues are the module's own under every model — so a Get
 * of its attributes 2 and 3 (read live: the driver's largest threshold * 512 / the scale the module runs) answers the
 * module's numbers, byte for byte what it answers with no model, while ONU2-G attribute 14 answers the model's value. One
 * side = one MIB built the template way (ONU2-G's init over its 257 line, its update, then the queues) with two of the
 * module's own queue lines: 0x0555 / 0x0aab / 0x02aa / 0x0555 (the 8-queue templates' upstream queues, 1440 lines of
 * etc/mibs) and 0x3556 x 4 (192 lines). The stub keeps what FIO_GPE_EGRESS_QUEUE_CFG_SET wrote and answers it to the
 * CFG_GET: the driver's real values (the corpus's fake driver answers zeros, so no replay sees these bytes). Before the
 * fix, scale 1 answered 0x0a00 / 0x3400 where the queues were configured at 1 (the G-010G-R on PPTP, the D-Link on VEIP)
 * and 0xffff / 0xffff where they were configured at 48 and read at 1 (AOCK67, the MitraStar, the Technicolor) */
struct pq_side {
	u8 a277[2][OMCI_BASELINE_CONTENT];   /* the Get answers of 277 0x8000 / 0x8001, attributes 2 + 3 */
	u16 v277[2], v14;                    /* attribute 2 of each; ONU2-G attribute 14 as the OLT receives it */
	u32 thr[2];                          /* green_max as the driver holds it */
	bool ok;
};

static void pq_side_run(u16 attr14, struct pq_side *s)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 d[40], rsp[OMCI_FRAME_MAX], c[4];
	struct omci_msg r;
	struct me *g;
	u32 i, k;

	memset(s, 0, sizeof *s);
	qs_ctx(&ctx, &mib, &cap);
	g = mib_me_find(&mib, 257, 0);
	set_be16(g->data + 40, attr14);                  /* the 257 line (a model's text or row; the module's own: 48) */
	omcid_onu2_g_init(&mib, g);                      /* the MIB build: the init over the line's bytes, then the update */
	s->ok = g->cls->update(&ctx, &mib, g) == OMCI_MR_OK;
	pq_data(d, 0x80000000u, 0xff00, 3, 1);
	s->ok = s->ok && mk_me(&ctx, &mib, 277, 0x8000, d, 38) == OMCI_MR_OK;
	pq_data(d, 0x80000001u, 0xff00, 3, 1);
	for (i = 0; i < 4; i++)
		set_be16(d + 26 + 2 * i, 0x3556);
	s->ok = s->ok && mk_me(&ctx, &mib, 277, 0x8001, d, 38) == OMCI_MR_OK;
	for (k = 0; k < 2; k++) {
		s->thr[k] = Q.eq[k].drop_threshold_green_max;
		set_be16(c, 0x6000);
		s->ok = s->ok && xfer(&ctx, &mib, (u16)(1 + k), OMCI_ACT_GET, 277, (u16)(0x8000 + k), c, 2, rsp, &r) == 0 &&
			r.content[0] == OMCI_MR_OK;
		memcpy(s->a277[k], r.content, sizeof s->a277[k]);
		s->v277[k] = get_be16(r.content + 3);
	}
	set_be16(c, 0x0004);
	s->ok = s->ok && xfer(&ctx, &mib, 3, OMCI_ACT_GET, 257, 0, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		get_be16(r.content + 1) == 0x0004;
	s->v14 = get_be16(r.content + 3);
}

static void t_qos_pq_scale_answers(void)
{
	struct pq_side own, model;

	pq_side_run(OMCID_PQ_SCALE_OWN, &own);           /* no model: every one of the module's templates states 48 */
	pq_side_run(1, &model);                          /* the G-010G-R's and the D-Link's texts, the MitraStar's row */
	expect(own.ok && model.ok && own.thr[0] == 256 && own.thr[1] == 1280 && model.thr[0] == 256 && model.thr[1] == 1280,
	       "pq scale own: answers — the driver holds the module's thresholds under both (0x0aab * 48 >> 9 = 256, 0x3556 -> 1280)");
	expect(own.v277[0] == 0x0aaa && own.v277[1] == 0x3555 && get_be16(own.a277[0] + 5) == 0x0aaa &&
	       get_be16(own.a277[1] + 5) == 0x3555,
	       "pq scale own: answers — with no model a Get of 277 attributes 2 + 3 answers 0x0aaa and 0x3555 (256 / 1280 * 512 / 48)");
	expect(memcmp(own.a277, model.a277, sizeof own.a277) == 0,
	       "pq scale own: answers — under a model stating scale 1 the 277 Get answers are byte for byte the no-model ones");
	expect(own.v14 == OMCID_PQ_SCALE_OWN && model.v14 == 1,
	       "pq scale own: answers — a Get of ONU2-G attribute 14 answers the line's value: 48 with no model, the model's 1");
}
OMCID_UTEST(t_qos_pq_scale_answers);

/*@ W1151, OMCID-FIX(driver shapers kept): the shaper indices a stock2 template's queues take. Every stock2 template builds the DS
 * scheduler 0xff43 (its shaper first, key 128) and 64 upstream priority queues, 8 per T-CONT scheduler 0xff00..0xff07 — 65
 * shapers. mod_onu owns 64-66 before any omcid runs (7.5.1 gpe_shaper_create @0x29778: the host netdev's path, epn 68, at
 * 512 kbit/s, and epn 69 / 71); stock2 handed the 65th queue index 64 and re-linked the driver's host-path shaper to it (the
 * live unit and all 48 tester TBST captures: shaper 64 -> input 0x3f, SBIT[0x220] still naming it). Ours: 0..63 as stock2,
 * then 67; never 64, 65 or 66, also for a queue an OLT adds past the template. */
static void t_qos_tbs_driver_kept(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 d[40];
	u32 tbs = 0, bad = 0, k;

	qs_ctx(&ctx, &mib, &cap);
	set_scale(&mib, 48);
	ts_data(d, 0, 0, 0, 0);
	expect(mk_me(&ctx, &mib, 278, 0xff43, d, 6) == OMCI_MR_OK && Q.tbs_created[0] == 1 && Q.tbs_sbin[0] == OMCID_TBS_DS_INPUT,
	       "tbs driver kept: the DS scheduler 0xff43's shaper is index 0 (stock2's)");
	for (k = 0; k < 64; k++) {
		pq_data(d, ((0x8000u + k / 8u) << 16) | (k % 8u), (u16)(0xff00u + k / 8u), 0, 0);
		if (mk_me(&ctx, &mib, 277, (u16)(0x8000u + k), d, 38) != OMCI_MR_OK)
			bad++;
	}
	expect(bad == 0, "tbs driver kept: the 64 upstream queues created");
	for (k = 0; k < 63; k++)
		if (omci_qos_map_index_get(&ctx, QOS_MAP_PQ_TBS, 0x8000u + k, &tbs) != 0 || tbs != k + 1u ||
		    Q.tbs_created[k + 1] != 1 || Q.tbs_sbin[k + 1] != k)
			bad++;
	expect(bad == 0, "tbs driver kept: queues 0x8000..0x803e take shapers 1..63 on their own inputs (stock2's indices)");
	expect(omci_qos_map_index_get(&ctx, QOS_MAP_PQ_TBS, 0x803f, &tbs) == 0 && tbs == 67 && Q.tbs_created[67] == 1 &&
	       Q.tbs_sbin[67] == 0x3f, "tbs driver kept: the 65th shaper (queue 0x803f, input 0x3f) is index 67, past the driver's");
	expect(!Q.tbs_created[64] && !Q.tbs_created[65] && !Q.tbs_created[66],
	       "tbs driver kept: no TOKEN_BUCKET_SHAPER_CREATE of the driver's 64, 65 or 66");
	pq_data(d, 0x80080000u, 0xff08, 0, 0);   /* a queue an OLT adds past the template */
	expect(mk_me(&ctx, &mib, 277, 0x8040, d, 38) == OMCI_MR_OK &&
	       omci_qos_map_index_get(&ctx, QOS_MAP_PQ_TBS, 0x8040, &tbs) == 0 && tbs == 68 && Q.tbs_created[68] == 1 &&
	       !Q.tbs_created[64] && !Q.tbs_created[65] && !Q.tbs_created[66], "tbs driver kept: a 66th shaper is index 68");
}
OMCID_UTEST(t_qos_tbs_driver_kept);

/*@ W1151: the same on the live unit's own template (fixtures/mibs/data_1g_8q_us1280_ds512.ini, a byte copy of stock2's), built the
 * daemon's way — a forced MIB reset through the template loader: 65 shapers created, none of them 64-66, and queue 0x803f
 * (T-CONT 0x8007, leaf 7: input 0x3f — the live line's queue 63) at 67. Before the fix this build created {64, 0x3f}, as stock2's
 * omcid does on the live unit's recording (omcid_exec_diff, 2026-11-07). */
static char g_tk_tmpl[32768];
static u32 g_tk_len;
static struct omcid_mibfile_res g_tk_res;
static int tk_tmpl(struct omci_ctx *ctx, struct mib *m) { return omcid_mibfile_load(ctx, m, g_tk_tmpl, g_tk_len, &g_tk_res); }
/* the shared fake's GPE table model (ME 11's LAN-port row) + a four-port map, under this file's QoS model */
static int tk_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	(void)cap_issue(ctx, cmd, data, size);
	if (cmd == OMCID_IOC_ONU_PORTMAP_GET) {
		struct onu_portmap pm = { 4, { 0, 1, 2, 3 } };
		memcpy(data, &pm, sizeof pm);
		return 0;
	}
	return qs_issue(ctx, cmd, data, size);
}

static void t_qos_tbs_driver_kept_template(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u32 n = 0, tbs = 0, k;
	long len;
#if defined(__mips__)
	len = io_read_file("src/omcid/test/fixtures/mibs/data_1g_8q_us1280_ds512.ini", g_tk_tmpl, sizeof g_tk_tmpl);
#else
	FILE *f = fopen("src/omcid/test/fixtures/mibs/data_1g_8q_us1280_ds512.ini", "rb");
	len = f ? (long)fread(g_tk_tmpl, 1, sizeof g_tk_tmpl - 1, f) : -1;
	if (f)
		fclose(f);
#endif
	expect(len > 0, "tbs driver kept: the live unit's template fixture is readable (run from omci-utils-ng/)");
	if (len <= 0)
		return;
	g_tk_tmpl[len] = 0;
	g_tk_len = (u32)len;
	qs_ctx(&ctx, &mib, &cap);
	cap.fake = true;
	ctx.dev_issue = tk_issue;
	omcid_run_defaults(&ctx);
	portmap_set(&ctx, 4, NULL);
	ctx.run.tmpl_load = tk_tmpl;
	memset(&g_tk_res, 0, sizeof g_tk_res);
	memset(Q.tbs_created, 0, sizeof Q.tbs_created);
	(void)mib_reset_ex(&ctx, &mib, true);
	for (k = 0; k < 256; k++)
		n += Q.tbs_created[k];
	if (n != 65 || g_tk_res.err)
		SAY("    tbs driver kept: template build: %u created, err %d at line %u (%s); %u shapers\n", g_tk_res.created,
		    g_tk_res.err, g_tk_res.err_line, g_tk_res.msg, n);
	expect(g_tk_res.err == 0 && g_tk_res.created > 100,
	       "tbs driver kept: the template built (the control: a build that stopped early proves nothing)");
	expect(n == 65, "tbs driver kept: the template's build creates 65 shapers (64 US queues + the DS scheduler's)");
	expect(!Q.tbs_created[64] && !Q.tbs_created[65] && !Q.tbs_created[66],
	       "tbs driver kept: the template's build creates none of the driver's 64, 65, 66");
	expect(omci_qos_map_index_get(&ctx, QOS_MAP_PQ_TBS, 0x803f, &tbs) == 0 && tbs == 67 && Q.tbs_created[67] == 1 &&
	       Q.tbs_sbin[67] == 0x3f, "tbs driver kept: the template's queue 0x803f (input 0x3f) is shaper 67");
}
OMCID_UTEST(t_qos_tbs_driver_kept_template);

/* ============================================================================ 277 Priority queue (DS) ======= */
static void t_qos_pq_ds(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 d[40];

	qs_ctx(&ctx, &mib, &cap);
	ctx.portmap.cnt_lport = 2;
	ctx.portmap.map[0] = 1;
	ctx.portmap.map[1] = 0;
	memset(ctx.api.color_marking_us, 9, sizeof ctx.api.color_marking_us);
	pq_data(d, 0x01010000u, 0xff43, 0, 3);
	qs_mark(&cap);
	expect(mk_me(&ctx, &mib, 277, 0x0080, d, 38) == OMCI_MR_OK && Q.n == 3 && Q.cmd[0] == OMCID_IOC_GPE_EQUEUE_CREATE &&
	       qs_count(OMCID_IOC_GPE_TBS_CREATE) == 0, "277 DS 0x0080: EQUEUE_CREATE, CFG_GET, CFG_SET, no shaper");
	expect(Q.eqc[0x80].egress_port_number == 67 - 1 && Q.eqc[0x80].scheduler_input == 0x43u * 8,
	       "277 DS: egress = 67 - port_map[uni 0x0101 - 1], input = 0x43 * 8 + 0");
	expect(ctx.api.color_marking_ds[0] == 3 && ctx.api.color_marking_ds[1] == 0 && ctx.api.color_marking_us[0] == 9,
	       "277 DS create: only LAN 0's DS marking = 3");
	pq_data(d, 0x01020003u, 0xff42, 0, 0);
	expect(mk_me(&ctx, &mib, 277, 0x0089, d, 38) == OMCI_MR_OK && Q.eqc[0x89].egress_port_number == 67 &&
	       Q.eqc[0x89].scheduler_input == 0x42u * 8 + 3, "277 DS uni 0x0102 -> lport 1 -> port 0 -> egress 67, leaf 3");
	qs_mark(&cap);
	pq_data(d, 0x01000000u, 0xff43, 0, 0);
	expect(mk_me(&ctx, &mib, 277, 0x0090, d, 38) == OMCI_MR_PROC_ERR && Q.n == 0,
	       "277 DS uni with low byte 0 -> uni2lan fails before any ioctl");
	pq_data(d, 0x01050000u, 0xff43, 0, 0);
	expect(mk_me(&ctx, &mib, 277, 0x0091, d, 38) == OMCI_MR_PROC_ERR && Q.n == 0,
	       "277 DS lport 4 >= the port map's 2 -> -3, no ioctl");
}
OMCID_UTEST(t_qos_pq_ds);

/* ===================================================================== T-CONT mapper + slot walk (262) ====== */
static void t_qos_tcont(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[8], d[4] = { 0, 0xff, 1, 1 };
	struct omci_msg r;
	u32 idx = 99;

	qs_ctx(&ctx, &mib, &cap);
	Q.tcont[0].alloc_id = 0x10;
	Q.tcont[3].alloc_id = 0x200;
	Q.tcont[3].pre_egress_port = 5;
	expect(mk_me(&ctx, &mib, 262, 0x8000, d, 4) == OMCI_MR_OK && mk_me(&ctx, &mib, 262, 0x8001, d, 4) == OMCI_MR_OK,
	       "262 0x8000/0x8001 created (template: TCONT_CREATE)");

	/* a fresh Alloc-ID: walk 0..31, first free = 1, map, tail GET + SET {1, alloc, reg = me & 0xff, pre 127} */
	set_be16(c, 0x8000); set_be16(c + 2, 0x100);
	qs_mark(&cap);
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_SET, 262, 0x8000, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "262 Set alloc 0x100 -> result 0");
	expect(Q.n == 34 && qs_count(OMCID_IOC_GPE_TCONT_GET) == 33 && Q.cmd[33] == OMCID_IOC_GPE_TCONT_SET,
	       "262: 32 walk GETs, the tail GET, then TCONT_SET");
	expect(omci_qos_map_index_get(&ctx, QOS_MAP_TCONT, 0x8000, &idx) == 0 && idx == 1 && Q.tcont[1].alloc_id == 0x100 &&
	       Q.tcont[1].reg_egress_port == 0 && Q.tcont[1].pre_egress_port == 127, "262: mapped to the first free T-CONT 1, pre 127");
	/* mapped: GET(idx), tail GET, SET with the new Alloc-ID, pre as read */
	set_be16(c + 2, 0x101);
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 2, OMCI_ACT_SET, 262, 0x8000, c, 4, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && Q.n == 3 && Q.cmd[2] == OMCID_IOC_GPE_TCONT_SET && Q.tcont[1].alloc_id == 0x101 &&
	       Q.tcont[1].pre_egress_port == 127, "262 mapped: GET, GET, SET alloc 0x101");
	/* an Alloc-ID a driver T-CONT already carries: that slot */
	set_be16(c + 2, 0x200);
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 3, OMCI_ACT_SET, 262, 0x8001, c, 4, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && qs_count(OMCID_IOC_GPE_TCONT_GET) == 5 &&
	       omci_qos_map_index_get(&ctx, QOS_MAP_TCONT, 0x8001, &idx) == 0 && idx == 3 && Q.tcont[3].reg_egress_port == 1 &&
	       Q.tcont[3].pre_egress_port == 5, "262 0x8001 alloc 0x200: matched at slot 3 after 4 GETs, pre kept");
	/* deactivate: TCONT_DELETE {idx}, map removed; with IOP 0x02 nothing at all. 0xffff never reaches the update: the
	 * default validate (0x42a980) bounds attr 1 to 0..0xfff -> 3 + exec 0x8000, no ioctl (DATA: difffuzz replay of stock2) */
	set_be16(c + 2, 0xffff);
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 4, OMCI_ACT_SET, 262, 0x8000, c, 4, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x8000 && Q.n == 0 &&
	       omci_qos_map_index_get(&ctx, QOS_MAP_TCONT, 0x8000, &idx) == 0, "262 alloc 0xffff: refused by the validate, still mapped");
	set_be16(c + 2, 0x00ff);
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 40, OMCI_ACT_SET, 262, 0x8000, c, 4, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && Q.n == 1 && Q.cmd[0] == OMCID_IOC_GPE_TCONT_DELETE && Q.last_u32[0x1e] == 1 &&
	       omci_qos_map_index_get(&ctx, QOS_MAP_TCONT, 0x8000, &idx) == OMCI_API_NOT_FOUND, "262 alloc 0xff: TCONT_DELETE {1}, unmapped");
	ctx.iop_mask = 0x02;
	set_be16(c + 2, 0x00ff);
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 5, OMCI_ACT_SET, 262, 0x8001, c, 4, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && Q.n == 0 && omci_qos_map_index_get(&ctx, QOS_MAP_TCONT, 0x8001, &idx) == 0,
	       "262 alloc 0xff with IOP 0x02: no ioctl, still mapped (@0x423a9c)");
	ctx.iop_mask = 0;
	/* shutdown: the map only */
	qs_mark(&cap);
	expect(omcid_qos_me_shutdown(&ctx, &mib, mib_me_find(&mib, 262, 0x8001)) == OMCI_MR_OK && Q.n == 0 &&
	       omci_qos_map_index_get(&ctx, QOS_MAP_TCONT, 0x8001, &idx) == OMCI_API_NOT_FOUND, "262 shutdown: map removed, no ioctl");
	/* a GET failure during the walk, no free slot seen yet -> that error */
	for (u32 i = 0; i < 32; i++)
		Q.tcont[i].alloc_id = 0x10;
	set_be16(c + 2, 0x300);
	Q.fail_cmd = OMCID_IOC_GPE_TCONT_GET; Q.fail_left = 1;
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 6, OMCI_ACT_SET, 262, 0x8000, c, 4, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x8000 && Q.n == 1,
	       "262: the walk's first GET fails -> the update fails: 3 + exec 0x8000 (stock2 Set core 0x42a03a), no SET");
}
OMCID_UTEST(t_qos_tcont);

/* ================================================== GEM-CTP: option 2, the GEM meters, ADD, exceptions, Delete == */
static void t_qos_gemctp_opt2(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[24], d[40];
	struct omci_msg r;
	u32 v = 0, dsm = 0, usm = 0, td1 = 0, td2 = 0;
	struct me *ctp;
	struct omci_qos_td td;

	qs_ctx(&ctx, &mib, &cap);
	set_tm(&mib, 2);
	(void)mib_me_create(&mib, 262, 0x8001, NULL);
	(void)mib_me_create(&mib, 277, 0x8001, NULL);          /* validate (option 2, OMCC 0xA0): tm_us must be a queue */
	td_content(c, 1000, 2000, 300, 400, 1, 0, 0, 1);
	(void)xfer(&ctx, &mib, 1, OMCI_ACT_CREATE, 280, 1, c, 20, rsp, &r);
	td_content(c, 5000, 6000, 700, 800, 0, 0, 0, 2);
	(void)xfer(&ctx, &mib, 2, OMCI_ACT_CREATE, 280, 2, c, 20, rsp, &r);
	(void)omci_map_index_get(&ctx, OMCI_MAP_TRAFFDESCR, 1, &td1);
	(void)omci_map_index_get(&ctx, OMCI_MAP_TRAFFDESCR, 2, &td2);

	/* the T-CONT's queue 0x8008 owns a shaper (US queue): option 2 must still NOT program it (the shaper arm is option 1) */
	pq_data(d, 0x80010000u, 0, 0, 0);
	(void)mk_me(&ctx, &mib, 277, 0x8008, d, 38);
	Q.absent_gem = 0x400;   /* the port is new: GET fails -> ADD */
	Q.add_gpix = 7;
	ctp_content(c, 0x400, 0x8001, 3, 0x8001, 1, 0x0080, 2);
	qs_mark(&cap);
	expect(xfer(&ctx, &mib, 3, OMCI_ACT_CREATE, 268, 0x10, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "268 option 2 Create -> result 0");
	ctp = mib_me_find(&mib, 268, 0x10);
	expect(ctp && get_be16(ctp->data + 10) == 0x0080 && get_be16(ctp->data + 13) == 2 && ctp->data[9] == 0,
	       "268 Create: attrs 7 + 9 parsed at their offsets (sbc 0xFA80 — attr 6 is not set-by-create)");
	/*@ the two validates (create worker 0x429ca6 + me_data_write 0x40b06a) each read ONU-G attr 4 through me_attr_get
	 * (0x417998): its serial-number getter, one FIO_GTC_SERIAL_NUMBER_GET per read (#375 phase 3) */
	expect(Q.cmd[0] == OMCID_IOC_GTC_SERIAL_NUMBER_GET && Q.cmd[1] == OMCID_IOC_GTC_SERIAL_NUMBER_GET,
	       "268 Create: the two validates' ONU-G reads (GTC_SERIAL_NUMBER_GET x2) come first");
	expect(Q.cmd[2] == OMCID_IOC_GPE_SCE_CONSTANTS_GET && Q.cmd[3] == OMCID_IOC_GPE_SCE_CONSTANTS_SET &&
	       Q.sce[OMCID_SCE_ANI_PCP_EN_WORD] == 1 && ctx.api.qos.ani_pcp_enabled == 1,
	       "268 option 2, tm_us == T-CONT: SCE ani_pcp_en = 1 first after them (@0x43b92c)");
	expect(ctp && get_be16(ctp->data + 5) == (((0x8001 & 0x7fff) + 0x1000) << 3),
	       "268 option 2: the stored US traffic-management pointer rewritten to 0x8008 (@0x41786e)");
	expect(Q.cmd[4] == OMCID_IOC_GPE_GEM_PORT_GET && Q.cmd[5] == OMCID_IOC_GPE_GEM_PORT_ADD,
	       "268: GEM_PORT_GET failed -> GEM_PORT_ADD");
	expect(omci_qos_map_index_get(&ctx, QOS_MAP_GEMCTP, 0x10, &v) == 0 && v == (0x400u << 16 | 7),
	       "268: mapped to gem_port_id << 16 | gpix 7");
	expect(rowget(&cap, OMCID_GPE_TBL_US_GEM_PORT, 7, USG_VALID) == 1 &&
	       rowget(&cap, OMCID_GPE_TBL_US_GEM_PORT, 7, USG_EGRESS_QUEUE_INDEX) == 0x08 &&
	       rowget(&cap, OMCID_GPE_TBL_US_GEM_PORT, 7, USG_QUEUE_MARKING) == 1,
	       "268 US row: valid, egress queue = the (rewritten) US queue & 0xff, queue marking 1");
	expect(Q.exc[5].egress_exception_mask == OMCID_EXC_IGMP_MLD && Q.exc[5].ingress_exception_mask == OMCID_EXC_IGMP_MLD &&
	       Q.ani[7].us_exception_profile == 5 && Q.ani[7].ds_exception_profile == 5,
	       "268: exception profile 5 gets the IGMP/MLD bit both ways; gpix 7 uses profile 5 both ways");
	expect(rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 7, DSG_INGRESS_COLOR) == 3, "268 DS row: ingress colour marking 3 (7.5.1)");
	expect(omci_qos_map_index_get(&ctx, QOS_MAP_DS_METER, 0x10, &dsm) == 0 &&
	       omci_qos_map_index_get(&ctx, QOS_MAP_US_METER, 0x10, &usm) == 0 && dsm == 5 && usm == 6,
	       "268: DS meter (created first) 5, US meter 6");
	expect(rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 7, DSG_METER_EN) == 1 && rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 7, DSG_METER_ID) == 5 &&
	       rowget(&cap, OMCID_GPE_TBL_US_GEM_PORT, 7, USG_METER_EN) == 1 && rowget(&cap, OMCID_GPE_TBL_US_GEM_PORT, 7, USG_METER_ID) == 6,
	       "268: DS row ds_gem_meter 5 enabled, US row us_gem_meter 6 enabled");
	expect(Q.meter[5].cir == 5000 && Q.meter[5].pir == 6000 && Q.meter[5].cbs == 700 && Q.meter[5].pbs == 800 &&
	       Q.meter[5].color_aware == 0 && Q.meter[5].mode == 2 && Q.meter[6].cir == 1000 && Q.meter[6].color_aware == 1 &&
	       Q.meter[6].mode == 1, "268: METER_CFG_SET = each TD's rates, colour mode, meter type");
	{
		int m = qs_pos(OMCID_IOC_GPE_METER_CFG_SET, 0), m2 = qs_pos(OMCID_IOC_GPE_METER_CFG_SET, 1);
		expect(m > 0 && m2 > 0 && Q.cmd[m - 1] == OMCID_IOC_GPE_TABLE_ENTRY_SET && Q.cmd[m2 - 1] == OMCID_IOC_GPE_TABLE_ENTRY_SET,
		       "268: each meter's table row is written right BEFORE its METER_CFG_SET (7.5.1 order)");
	}
	expect(omci_api_traffic_descriptor_get(&ctx, td2, &td) == 0 && td.meter_en[0] == 1 && td.meter_idx[0] == 5,
	       "268: meter 5 attached to TD 2");
	expect(qs_count(OMCID_IOC_GPE_TBS_CFG_SET) == 0, "268 option 2: no shaper programmed for queue 0x8008 (option-1 arm only)");
	expect(rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 7, DSG_QUEUE_SEL_MODE) == 0 &&
	       rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 7, DSG_EGRESS_QUEUE_OFF) == 0 && qs_count(OMCID_IOC_GPE_EQUEUE_CFG_GET) == 0,
	       "268: DS queue 0x0080 absent -> 0xffff -> prio selection reset, no queue read");

	/*@ a TD change re-programs its meters (@0x442326) */
	set_be16(c, 0x8000); set_be32(c + 2, 9000);
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 4, OMCI_ACT_SET, 280, 2, c, 6, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && Q.n == 1 && Q.meter[5].cir == 9000, "280 Set CIR: TD 2's meter 5 re-programmed");

	/* the DS queue path: an existing enabled queue on a UNI egress port -> its leaf as the queue offset */
	pq_data(d, 0x01010000u, 0xff43, 0, 0);
	(void)mib_me_create(&mib, 277, 0x0080, NULL);
	Q.eq[0x80].enable = 1;
	Q.path_epn = 65;
	Q.path_leaf = 5;
	ctp_content(c, 0x401, 0x8001, 3, 0x8001, 0xffff, 0x0080, 0xffff);
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 5, OMCI_ACT_CREATE, 268, 0x11, c, 13, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && qs_count(OMCID_IOC_GPE_SCE_CONSTANTS_SET) == 0 &&
	       qs_count(OMCID_IOC_GPE_EQUEUE_PATH_GET) == 1 &&
	       rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 0, DSG_EGRESS_QUEUE_OFF) == 5,
	       "268 #2: ani_pcp already on (no SCE); queue 0x80 on port 65 -> egress_queue_offset = leaf 5");
	qs_mark(&cap);
	Q.path_epn = 10;
	set_be16(c, 0x0200); set_be16(c + 2, 0x0080);
	{   /* the stored attr 7 (@10) differs, so the Set is a change (a re-Set of the stored value is a no-op, 0x429f3a) */
		struct me *ctp11 = mib_me_find(&mib, 268, 0x11);
		ctp11->data[10] = 0xff; ctp11->data[11] = 0xff;
	}
	(void)xfer(&ctx, &mib, 6, OMCI_ACT_SET, 268, 0x11, c, 4, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && qs_count(OMCID_IOC_GPE_GEM_PORT_SET) == 1 && qs_count(OMCID_IOC_GPE_GEM_PORT_ADD) == 0,
	       "268 mapped Set: GEM_PORT_SET");
	expect(Q.cmd[Q.n - 1] == OMCID_IOC_GPE_EQUEUE_PATH_GET, "268: a path outside ports 64..67 -> no prio selection write");

	/*@ OMCID-FIX(gem set keeps port state) (TASKS #858): a Set of the mapped CTP 0x11 (port 0x401, gpix 0) SETs the port's
	 * current state — the Port-ID's decryption as GEM_PORT_GET reads it (stock2 sent 0, which the 7.5.1 driver turns into a
	 * clear). A GET that fails (the driver holds no index for the Port-ID) -> 0, as stock2, and the Set still answers 0. */
	{
		static const struct { u32 enc, absent, want; u8 tci; const char *what; } k[] = {
			{ 1, 0xffffffffu, 1, 0x20, "268 mapped Set, the Port-ID decrypted: the SET carries encryption_enable 1" },
			{ 0, 0xffffffffu, 0, 0x21, "268 mapped Set, the Port-ID not decrypted: the SET carries encryption_enable 0" },
			{ 1, 0x401, 0, 0x22, "268 mapped Set, GEM_PORT_GET fails: the SET carries 0 (stock2's value), result 0" },
		};
		u32 absent0 = Q.absent_gem;
		for (u32 i = 0; i < ARRAY_LEN(k); i++) {
			struct me *ctp11 = mib_me_find(&mib, 268, 0x11);
			ctp11->data[10] = 0xff; ctp11->data[11] = 0xff;   /* a change, as above */
			Q.gem_enc = k[i].enc;
			Q.absent_gem = k[i].absent;
			memset(&Q.gem_set, 0xa5, sizeof Q.gem_set);
			qs_mark(&cap);
			(void)xfer(&ctx, &mib, k[i].tci, OMCI_ACT_SET, 268, 0x11, c, 4, rsp, &r);
			expect(r.content[0] == OMCI_MR_OK && qs_count(OMCID_IOC_GPE_GEM_PORT_SET) == 1 &&
			       qs_pos(OMCID_IOC_GPE_GEM_PORT_GET, 0) >= 0 &&
			       qs_pos(OMCID_IOC_GPE_GEM_PORT_GET, 0) < qs_pos(OMCID_IOC_GPE_GEM_PORT_SET, 0) &&
			       Q.gem_set.gem_port_id == 0x401 && Q.gem_set.gem_port_index == 0 && Q.gem_set.data_direction == 3 &&
			       Q.gem_set.encryption_enable == k[i].want, k[i].what);
		}
		Q.gem_enc = 0;
		Q.absent_gem = absent0;
	}
	/* ... and the multicast case: the type-6 bridge port's arm (GET, is_mc 1, SET — stock2 0x43ca78-0x43cbec) marks CTP
	 * 0x11's port multicast; a later Set of the CTP keeps it multicast (stock2's zeroed SET made it unicast) */
	(void)omci_map_explicit(&ctx, OMCI_MAP_MACBRIDGE, 0x0001, 2);
	ctx.api.bridge[2].valid = 1;
	(void)omci_api_multicast_gem_interworking_tp_update(&ctx, 0x0511, 0x0011);
	memset(&Q.gem_set, 0, sizeof Q.gem_set);
	expect(omci_api_mac_bridge_port_config_data_update(&ctx, 0x0302, 0x0001, 1, 6, 0x0511, 0xffff, 0xffff, 0, 1, 0) == 0 &&
	       Q.gem_set.gem_port_id == 0x401 && Q.gem_set.gem_port_is_mc == 1,
	       "268 multicast: the type-6 bridge port marks the CTP's GEM port multicast");
	{
		struct me *ctp11 = mib_me_find(&mib, 268, 0x11);
		ctp11->data[10] = 0xff; ctp11->data[11] = 0xff;   /* a change, as above */
	}
	memset(&Q.gem_set, 0xa5, sizeof Q.gem_set);
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 0x23, OMCI_ACT_SET, 268, 0x11, c, 4, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && qs_count(OMCID_IOC_GPE_GEM_PORT_SET) == 1 && Q.gem_set.gem_port_id == 0x401 &&
	       Q.gem_set.gem_port_index == 0 && Q.gem_set.data_direction == 3 && Q.gem_set.gem_port_is_mc == 1 &&
	       Q.gem_set.gem_port_is_omci == 0 && Q.gem_set.encryption_enable == 0,
	       "268 mapped Set of the multicast CTP: the SET keeps is_mc 1");

	/*@ the DS TD pointer set to null: gemport_meter_add's TD miss -> gemport_meter_delete DS (@0x445cb4): row cleared */
	set_be16(c, 0x0080); set_be16(c + 2, 0xffff);
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 8, OMCI_ACT_SET, 268, 0x10, c, 4, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && qs_count(OMCID_IOC_GPE_METER_DELETE) == 1 && Q.last_u32[0x11] == 5 &&
	       rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 7, DSG_METER_EN) == 0 && rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 7, DSG_METER_ID) == 0 &&
	       omci_qos_map_index_get(&ctx, QOS_MAP_DS_METER, 0x10, &v) == OMCI_API_NOT_FOUND,
	       "268 Set DS TD null: DS meter 5 cleared in the row, deleted, unmapped");
	/* Delete: meters released, rows cleared, GEM port deleted, ani_pcp off, gem2pq emptied, unmapped */
	ctx.api.qos.gem2pq[3].mapped = 1;
	qs_mark(&cap);
	expect(xfer(&ctx, &mib, 7, OMCI_ACT_DELETE, 268, 0x10, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "268 Delete -> result 0");
	expect(qs_count(OMCID_IOC_GPE_METER_DELETE) == 1 && Q.last_u32[0x11] == 6 && rowget(&cap, OMCID_GPE_TBL_US_GEM_PORT, 7, USG_VALID) == 0 &&
	       rowget(&cap, OMCID_GPE_TBL_DS_GEM_PORT, 7, DSG_METER_EN) == 0 && qs_count(OMCID_IOC_GPE_GEM_PORT_DELETE) == 1 &&
	       Q.last_u32[0x05] == 0x400, "268 Delete: the US meter 6 deleted, US/DS rows cleared, GEM_PORT_DELETE {0x400}");
	expect(Q.sce[OMCID_SCE_ANI_PCP_EN_WORD] == 0 && ctx.api.qos.ani_pcp_enabled == 0 && ctx.api.qos.gem2pq[3].mapped == 0 &&
	       omci_qos_map_index_get(&ctx, QOS_MAP_GEMCTP, 0x10, &v) == OMCI_API_NOT_FOUND &&
	       omci_qos_map_index_get(&ctx, QOS_MAP_DS_METER, 0x10, &v) == OMCI_API_NOT_FOUND,
	       "268 Delete: ani_pcp_en 0, gem2pq emptied, the CTP and meter maps gone");
	expect(omci_api_traffic_descriptor_get(&ctx, td2, &td) == 0 && td.meter_en[0] == 0, "268 Delete: meter 5 detached from TD 2");
	(void)td1;
}
OMCID_UTEST(t_qos_gemctp_opt2);

/*@ OMCID-FIX(tcont first queue): option 2's upstream queue on a 4-queue layout (data_1g_4q.ini: T-CONT 0x8000 owns
 * 0x8000-0x8003, 0x8001 owns 0x8004-0x8007) is the T-CONT's own first queue, never stock2's 8-per-T-CONT 0x8008; a T-CONT
 * no queue names falls back to the formula */
static void t_qos_tcont_first_queue_4q(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	static struct me ctp;
	u16 pq = 0;
	qs_ctx(&ctx, &mib, &cap);
	set_tm(&mib, 2);
	for (u16 t = 0; t < 2; t++)
		for (u16 q = 0; q < 4; q++) {
			struct me *m = mib_me_create(&mib, 277, (u16)(0x8000u + 4u * t + q), NULL);
			if (m)
				set_be32(m->data + 9, ((0x8000u + t) << 16) | q);
		}
	memset(&ctp, 0, sizeof ctp);
	set_be16(ctp.data, 0x400);
	set_be16(ctp.data + 2, 0x8001);
	ctp.data[4] = 3;
	set_be16(ctp.data + 5, 0x8001);
	expect(omcid_gemctp_us_queue(&ctx, &mib, &ctp, false, &pq) == OMCID_USQ_TCONT_FIRST && pq == 0x8004,
	       "4-queue layout: T-CONT 0x8001's first upstream queue is 0x8004 (stock2's formula: 0x8008)");
	set_be16(ctp.data + 2, 0x8005);
	set_be16(ctp.data + 5, 0x8005);
	expect(omcid_gemctp_us_queue(&ctx, &mib, &ctp, false, &pq) == OMCID_USQ_TCONT_FIRST && pq == 0x8028,
	       "no queue names T-CONT 0x8005: the formula's 0x8028");
}
OMCID_UTEST(t_qos_tcont_first_queue_4q);

/*@ ======================================= GEM-CTP attribute 10 Encryption key ring (TASKS #629, OMCID-FIX(gem ctp key ring)) */
static void t_qos_gemctp_keyring(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[24], d[40];
	struct omci_msg r;
	struct me *ctp;

	qs_ctx(&ctx, &mib, &cap);
	set_tm(&mib, 2);
	(void)mib_me_create(&mib, 262, 0x8001, NULL);
	(void)mib_me_create(&mib, 277, 0x8001, NULL);
	pq_data(d, 0x80010000u, 0, 0, 0);
	(void)mk_me(&ctx, &mib, 277, 0x8008, d, 38);
	Q.absent_gem = 0x400;
	Q.add_gpix = 7;
	/*@ a 14-byte Create content: the 13 bytes of attributes 1-5, 7, 9 and, set-by-create since #629, attribute 10 = 3 */
	ctp_content(c, 0x400, 0x8001, 3, 0x8001, 0xffff, 0x0080, 0xffff);
	c[13] = 3;
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_CREATE, 268, 0x10, c, 14, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "268 key ring: a Create carrying attribute 10 (14 B) -> 0");
	ctp = mib_me_find(&mib, 268, 0x10);
	expect(ctp && ctp->data[15] == 3 && get_be16(ctp->data + 13) == 0xffff && get_be16(ctp->data + 10) == 0x0080,
	       "268 key ring: the 14th set-by-create byte is attribute 10 (offset 15); 7 and 9 where they were");
	set_be16(c, 0x0040);
	(void)xfer(&ctx, &mib, 2, OMCI_ACT_GET, 268, 0x10, c, 2, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && get_be16(r.content + 1) == 0x0040 && r.content[3] == 3,
	       "268 key ring: Get of attribute 10 answers the stored ring (stock2: 1, the attribute unknown)");
	set_be16(c, 0x0040);
	c[2] = 1;
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 3, OMCI_ACT_SET, 268, 0x10, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && ctp->data[15] == 1 && Q.n > 0,
	       "268 key ring: Set of attribute 10 = 1 stored (the CTP's update runs as for any changed Set)");
	set_be16(c, 0x0040);
	c[2] = 4;
	(void)xfer(&ctx, &mib, 4, OMCI_ACT_SET, 268, 0x10, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x0040 && ctp->data[15] == 1,
	       "268 key ring: Set of 4 -> 3 + exec 0x0040, unchanged (8.19.3's record bounds it 0..3)");
	/* a 13-byte Create (no attribute 10): the ring stays 0 — stock2's Create bytes give stock2's provisioning */
	Q.absent_gem = 0x401;
	ctp_content(c, 0x401, 0x8001, 3, 0x8001, 0xffff, 0x0080, 0xffff);
	expect(xfer(&ctx, &mib, 5, OMCI_ACT_CREATE, 268, 0x11, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       mib_me_find(&mib, 268, 0x11) && mib_me_find(&mib, 268, 0x11)->data[15] == 0,
	       "268 key ring: a 13-byte Create leaves attribute 10 at 0");
}
OMCID_UTEST(t_qos_gemctp_keyring);

/* ================================================== GEM-CTP: option 1, the gem2pq allocator and the shaper ==== */
static void t_qos_gemctp_opt1(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[24], d[40];
	struct omci_msg r;
	u32 td1 = 0;

	qs_ctx(&ctx, &mib, &cap);
	set_tm(&mib, 1);
	(void)mib_me_create(&mib, 262, 0x8000, NULL);
	(void)mib_me_create(&mib, 262, 0x8005, NULL);
	ts_data(d, 0x8000, 0, 1, 0);
	(void)mk_me(&ctx, &mib, 278, 0xff00, d, 6);
	pq_data(d, 0x80000000u, 0xff00, 0, 0);
	(void)mk_me(&ctx, &mib, 277, 0x8000, d, 38);
	pq_data(d, 0x80000001u, 0xff00, 0, 0);
	(void)mk_me(&ctx, &mib, 277, 0x8001, d, 38);
	td_content(c, 4000, 8000, 100, 200, 0, 0, 0, 1);
	(void)xfer(&ctx, &mib, 1, OMCI_ACT_CREATE, 280, 1, c, 20, rsp, &r);
	(void)omci_map_index_get(&ctx, OMCI_MAP_TRAFFDESCR, 1, &td1);

	cap.bind[0].gem_port_id = 0x500; cap.bind[0].gpix = 3;
	cap.bind[1].gem_port_id = 0x501; cap.bind[1].gpix = 4;
	cap.nbind = 2;
	ctp_content(c, 0x500, 0x8000, 3, 0x8000, 1, 0xffff, 0xffff);
	qs_mark(&cap);
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_CREATE, 268, 0x20, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "268 option 1 A Create -> result 0");
	expect(ctx.api.qos.gem2pq[0].mapped && ctx.api.qos.gem2pq[0].pqueue_id == 0x8000 && ctx.api.qos.gem2pq[0].gem_port_id == 0x500 &&
	       rowget(&cap, OMCID_GPE_TBL_US_GEM_PORT, 3, USG_EGRESS_QUEUE_INDEX) == 0x00, "268 A: slot 0 -> queue 0x8000");
	expect(qs_count(OMCID_IOC_GPE_TBS_CFG_SET) == 1 && Q.tbs[0].enable == 1 && Q.tbs[0].cir == 4000 && Q.tbs[0].pir == 8000 &&
	       Q.tbs[0].cbs == 100 && Q.tbs[0].pbs == 200 && Q.tbs[0].mode == 1 && qs_count(OMCID_IOC_GPE_METER_CREATE) == 0,
	       "268 A option 1: queue 0x8000's shaper 0 = TD 1 (per-TD 7.5.1 shaper_set), no US meter");
	ctp_content(c, 0x501, 0x8000, 3, 0x8000, 0xffff, 0xffff, 0xffff);
	(void)xfer(&ctx, &mib, 3, OMCI_ACT_CREATE, 268, 0x21, c, 13, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && ctx.api.qos.gem2pq[1].pqueue_id == 0x8001 &&
	       rowget(&cap, OMCID_GPE_TBL_US_GEM_PORT, 4, USG_EGRESS_QUEUE_INDEX) == 0x01, "268 B: slot 1 -> queue 0x8001");
	set_be16(c, 0x2000); c[2] = 3;
	(void)xfer(&ctx, &mib, 4, OMCI_ACT_SET, 268, 0x20, c, 3, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && ctx.api.qos.gem2pq[2].mapped == 0, "268 A re-Set: its slot is reused, no new slot");
	/* a third bidirectional port: both slots taken by other ports -> "Can't map US pqueue to GEM" */
	ctp_content(c, 0x502, 0x8000, 3, 0x8000, 0xffff, 0xffff, 0xffff);
	expect(xfer(&ctx, &mib, 5, OMCI_ACT_CREATE, 268, 0x22, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_PROC_ERR &&
	       !mib_me_find(&mib, 268, 0x22), "268 C: no free queue slot -> processing error, no instance");
	/* a T-CONT without a scheduler */
	ctp_content(c, 0x503, 0x8005, 3, 0x8005, 0xffff, 0xffff, 0xffff);
	expect(xfer(&ctx, &mib, 6, OMCI_ACT_CREATE, 268, 0x23, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_PROC_ERR,
	       "268 D: no scheduler on the T-CONT -> processing error");
	/* upstream-only: no allocator, attr 4 as stored */
	ctp_content(c, 0x504, 0x8005, 1, 0x8001, 0xffff, 0xffff, 0xffff);
	expect(xfer(&ctx, &mib, 7, OMCI_ACT_CREATE, 268, 0x24, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "268 E: US-only CTP needs no allocator");
}
OMCID_UTEST(t_qos_gemctp_opt1);

/*@ ======================================================================= GEM-CTP me_validate (@0x417948) ===== */
static void t_qos_gemctp_validate(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[24];
	struct omci_msg r;

	qs_ctx(&ctx, &mib, &cap);
	set_tm(&mib, 0);
	ctp_content(c, 0x600, 0x8009, 1, 0x8009, 0xffff, 0xffff, 0xffff);
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_CREATE, 268, 1, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0x5000, "268 option 0: unknown T-CONT (attr 2) + no such queue (attr 4)");
	(void)mib_me_create(&mib, 262, 0x8009, NULL);
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_CREATE, 268, 1, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0x1000, "268 option 0: a T-CONT is not a queue -> attr 4");
	set_tm(&mib, 2);
	ctx.omcc_mask = 1;   /* OMCC 0x80: outside mask 1020 -> the quirk arm */
	ctp_content(c, 0x600, 0x800a, 1, 0x1234, 0xffff, 0xffff, 0xffff);
	expect(xfer(&ctx, &mib, 3, OMCI_ACT_CREATE, 268, 1, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0x5000, "268 option 2 outside mask 1020: attr 4 flagged because the T-CONT lookup failed (stock quirk)");
	ctp_content(c, 0x600, 0x8009, 1, 0x1234, 0xffff, 0xffff, 0xffff);
	expect(xfer(&ctx, &mib, 4, OMCI_ACT_CREATE, 268, 1, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "268 option 2 outside mask 1020, known T-CONT: no queue check");
	ctx.omcc_mask = 0;
	ctp_content(c, 0x601, 0x8009, 1, 0x1234, 0xffff, 0xffff, 0xffff);
	expect(xfer(&ctx, &mib, 5, OMCI_ACT_CREATE, 268, 2, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0x1000, "268 option 2 with OMCC 0xA0: tm_us must be a queue");
	set_tm(&mib, 1);
	ctp_content(c, 0x602, 0x800b, 1, 0x800b, 0xffff, 0xffff, 0xffff);
	expect(xfer(&ctx, &mib, 6, OMCI_ACT_CREATE, 268, 3, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR &&
	       get_be16(r.content + 1) == 0x5000, "268 option 1: tm_us == T-CONT, both unknown -> attrs 2 + 4");
	ctp_content(c, 0x602, 0x8009, 1, 0x7777, 0xffff, 0xffff, 0xffff);
	expect(xfer(&ctx, &mib, 7, OMCI_ACT_CREATE, 268, 3, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "268 option 1: tm_us != T-CONT -> only a warning");
	ctp_content(c, 0x603, 0x9999, 2, 0x9999, 0xffff, 0xffff, 0xffff);
	expect(xfer(&ctx, &mib, 8, OMCI_ACT_CREATE, 268, 4, c, 13, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "268 direction 2: nothing validated");
}
OMCID_UTEST(t_qos_gemctp_validate);

/* =========================================== MAC bridge port meters (group 2's TD legs; kills its survivor) == */
static void t_qos_bridge_meter(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[32];
	struct omci_msg r;
	u32 bp = 0, m = 0, td1 = 0;
	struct omci_qos_td td;

	qs_ctx(&ctx, &mib, &cap);
	td_content(c, 11000, 22000, 33, 44, 1, 0, 0, 2);
	(void)xfer(&ctx, &mib, 1, OMCI_ACT_CREATE, 280, 1, c, 20, rsp, &r);
	td_content(c, 55000, 66000, 77, 88, 0, 0, 0, 1);
	(void)xfer(&ctx, &mib, 2, OMCI_ACT_CREATE, 280, 2, c, 20, rsp, &r);
	(void)omci_map_index_get(&ctx, OMCI_MAP_TRAFFDESCR, 1, &td1);
	msbp_content(c, 1, 1, 0, 0x10, 0);
	(void)xfer(&ctx, &mib, 3, OMCI_ACT_CREATE, 45, 1, c, 17, rsp, &r);
	mbpcd_content(c, 1, 0xff, 0, 8);
	expect(xfer(&ctx, &mib, 4, OMCI_ACT_CREATE, 47, 0x0101, c, 14, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGEPORT, 0x0101, &bp) == 0, "47 internal port created");
	/* Set attr 11 outbound TD 2 + attr 12 inbound TD 1 */
	set_be16(c, 0x0030); set_be16(c + 2, 2); set_be16(c + 4, 1);
	qs_mark(&cap);
	expect(xfer(&ctx, &mib, 5, OMCI_ACT_SET, 47, 0x0101, c, 6, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK, "47 Set TDs -> 0");
	expect(qs_count(OMCID_IOC_GPE_METER_CREATE) == 2 && omci_map_index_get(&ctx, OMCI_MAP_BP_INGRESS_METER, 0x0101, &m) == 0 && m == 5,
	       "47: ingress meter created first = 5 (stock2 0x43c900 before 0x43c91a)");
	expect(rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_METER_INGRESS_EN) == 1 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_METER_ID_INGRESS) == 5 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_METER_EGRESS_EN) == 1 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_METER_ID_EGRESS) == 6,
	       "47: bridge-port row meter_id_ingress 5 + ENABLE bit, egress 6 + ENABLE (7.5.1 @0x444d18/@0x444dc0)");
	expect(Q.meter[5].cir == 11000 && Q.meter[5].mode == 2 && Q.meter[6].cir == 55000 && Q.meter[6].mode == 1,
	       "47: METER_CFG_SET = the inbound TD 1 on 5, the outbound TD 2 on 6");
	expect(omci_api_traffic_descriptor_get(&ctx, td1, &td) == 0 && td.meter_en[0] && td.meter_idx[0] == 5,
	       "47: meter 5 attached to TD 1");
	/* a re-apply with the same TDs reuses the meters (no new METER_CREATE). The stored pointers are made to differ first:
	 * a Set of the stored values is a no-op in stock2's Set core (0x429f3a) */
	qs_mark(&cap);
	{
		struct me *bp47 = mib_me_find(&mib, 47, 0x0101);
		bp47->data[19] = bp47->data[20] = bp47->data[21] = bp47->data[22] = 0xff;
	}
	(void)xfer(&ctx, &mib, 6, OMCI_ACT_SET, 47, 0x0101, c, 6, rsp, &r);
	expect(qs_count(OMCID_IOC_GPE_METER_CREATE) == 0 && qs_count(OMCID_IOC_GPE_METER_CFG_SET) == 2, "47 re-Set: meters reused");
	expect(omci_api_traffic_descriptor_get(&ctx, td1, &td) == 0 && td.meter_en[0] && !td.meter_en[1],
	       "47 re-Set: meter 5 re-attached in place (the global detach @0x441e8c first), not twice");
	/* inbound back to null: that meter released */
	set_be16(c, 0x0010); set_be16(c + 2, 0xffff);
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 7, OMCI_ACT_SET, 47, 0x0101, c, 4, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && qs_count(OMCID_IOC_GPE_METER_DELETE) == 1 && Q.last_u32[0x11] == 5 &&
	       rowget(&cap, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_METER_INGRESS_EN) == 0 &&
	       omci_map_index_get(&ctx, OMCI_MAP_BP_INGRESS_METER, 0x0101, &m) == OMCI_API_NOT_FOUND &&
	       omci_api_traffic_descriptor_get(&ctx, td1, &td) == 0 && td.meter_en[0] == 0,
	       "47 inbound TD null: ingress meter 5 disabled, deleted, unmapped, detached");
	/* Delete: the egress meter goes too */
	qs_mark(&cap);
	(void)xfer(&ctx, &mib, 8, OMCI_ACT_DELETE, 47, 0x0101, NULL, 0, rsp, &r);
	expect(r.content[0] == OMCI_MR_OK && qs_count(OMCID_IOC_GPE_METER_DELETE) == 1 && Q.last_u32[0x11] == 6,
	       "47 Delete: egress meter 6 deleted");
}
OMCID_UTEST(t_qos_bridge_meter);

/* ======================================== registry + MIB-Reset: the group's classes and state (base hook) ===== */
static void t_qos_registry_reset(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	static struct cap cap;
	u8 rsp[OMCI_FRAME_MAX], c[24];
	struct omci_msg r;
	u32 v;
	expect(omci_me_class_find(277) && omci_me_class_find(278) && omci_me_class_find(280), "registry: 277, 278, 280 resolve");
	qs_ctx(&ctx, &mib, &cap);
	td_content(c, 1, 1, 0, 0, 0, 0, 0, 0);
	(void)xfer(&ctx, &mib, 1, OMCI_ACT_CREATE, 280, 1, c, 20, rsp, &r);
	ctx.api.qos.ani_pcp_enabled = 1;
	(void)xfer(&ctx, &mib, 2, OMCI_ACT_MIB_RESET, 2, 0, NULL, 0, rsp, &r);
	expect(omci_map_index_get(&ctx, OMCI_MAP_TRAFFDESCR, 1, &v) == OMCI_API_NOT_FOUND && ctx.api.qos.td[0].valid == 0 &&
	       ctx.api.qos.ani_pcp_enabled == 0, "MIB-Reset: the TD map, records and flags are emptied");
	expect(xfer(&ctx, &mib, 3, OMCI_ACT_CREATE, 280, 1, c, 20, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "280 re-created after MIB-Reset");
}
OMCID_UTEST(t_qos_registry_reset);
