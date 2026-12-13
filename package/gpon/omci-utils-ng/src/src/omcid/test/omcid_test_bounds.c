/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_test_bounds.c — W874 (TASKS #648 (4) + the omcid-wide census, port_scoping/a4_specs/W874_omcid_bounds.md): the
 * growable pool (omcid_pool.h) and the mapper caps raised to the 7.5.1 driver's index spaces. Every check is named "w874 pool" /
 * "w874 map" (the mutants' groups, cli_mutants.py). The bounds of each class are tested in its own file (t_w874_* in
 * omcid_test_mcast.c, _vlan.c, _alarm.c, _pm.c, _misc.c). */
#include "omcid_test.h"
#include "omcid_pool.h"
#include "omcid_qos.h"
#include "omcid_mcast.h"
#include "omng_mem.h"
#include "base/base.h"
#include <string.h>

struct pe { bool used; u32 v; };
static struct pe pe_base[3];
static long pool_kb = -1;
static long pool_mem(void *user) { (void)user; return pool_kb; }

static void t_w874_pool(void)
{
	struct omcid_pool p = OMCID_POOL_OVER(pe_base, struct pe, used, "test: an element");
	struct pe *e[200];
	u32 idx = 99, per;
	u64 m0;
	memset(pe_base, 0, sizeof pe_base);
	p.per = 4;   /* small chunks: the test walks two of them */
	omcid_rows_mem_set(NULL, NULL);
	m0 = omcid_rows_mapped();
	expect(omcid_pool_cap(&p) == 3 && omcid_pool_chunks(&p) == 0, "w874 pool: the static part only, at first");
	for (u32 i = 0; i < 3; i++) {
		e[i] = omcid_pool_take(&p, &idx);
		expect(e[i] == &pe_base[i] && idx == i, "w874 pool: take() hands the static elements first, in order");
		e[i]->used = true;
		e[i]->v = i;
	}
	e[3] = omcid_pool_take(&p, &idx);
	expect(e[3] && idx == 3 && omcid_pool_chunks(&p) == 1 && omcid_pool_cap(&p) > 3 && omcid_rows_mapped() > m0,
	       "w874 pool: the 4th (past the static 3) grows one chunk");
	per = omcid_pool_cap(&p) - 3u;
	e[3]->used = true;
	e[3]->v = 3;
	for (u32 i = 4; i < 3u + per + 2u && i < ARRAY_LEN(e); i++) {
		e[i] = omcid_pool_take(&p, NULL);
		if (e[i]) {
			e[i]->used = true;
			e[i]->v = i;
		}
	}
	expect(omcid_pool_chunks(&p) == 2, "w874 pool: a second chunk when the first is full");
	expect(e[3]->v == 3 && omcid_pool_at(&p, 3) == e[3], "w874 pool: an element never moves when the pool grows");
	expect(omcid_pool_index(&p, e[3]) == 3 && omcid_pool_index(&p, e[1]) == 1 && omcid_pool_index(&p, (u8 *)e[3] + 1) == -1 &&
	       omcid_pool_index(&p, &idx) == -1, "w874 pool: index() of base / chunk elements, -1 for a non-element");
	expect(omcid_pool_at(&p, omcid_pool_cap(&p)) == NULL, "w874 pool: at() past the capacity is NULL");
	/* trim: only trailing chunks with no element held go */
	for (u32 i = 3u + per; i < 3u + per + 2u; i++)
		e[i]->used = false;
	omcid_pool_trim(&p);
	expect(omcid_pool_chunks(&p) == 1 && omcid_pool_at(&p, 3) == e[3] && e[3]->v == 3,
	       "w874 pool: trim gives back the trailing unused chunk, keeps the held one");
	e[3]->used = false;
	e[1]->used = false;
	expect(omcid_pool_take(&p, &idx) == &pe_base[1] && idx == 1, "w874 pool: a freed static element is taken again first");
	for (u32 i = 4; i < 3u + per; i++)
		e[i]->used = false;
	omcid_pool_trim(&p);
	expect(omcid_pool_chunks(&p) == 0 && omcid_pool_cap(&p) == 3 && omcid_rows_mapped() == m0,
	       "w874 pool: every chunk unused -> all given back, the directory too");
	/* the memory floor: a chunk is admitted only while MemAvailable >= floor + its size; unreadable -> admitted */
	for (u32 i = 0; i < 3; i++)
		pe_base[i].used = true;
	omcid_rows_mem_set(pool_mem, NULL);
	pool_kb = (long)OMNG_MEM_FLOOR_KB;
	expect(omcid_pool_take(&p, NULL) == NULL && omcid_pool_chunks(&p) == 0, "w874 pool: under the floor no chunk is made");
	pool_kb = (long)OMNG_MEM_FLOOR_KB + 1024L;
	expect(omcid_pool_take(&p, NULL) != NULL && omcid_pool_chunks(&p) == 1, "w874 pool: floor + room -> the chunk is made");
	pool_kb = -1;
	omcid_pool_release(&p);
	expect(omcid_pool_chunks(&p) == 0 && omcid_rows_mapped() == m0, "w874 pool: release gives every chunk back");
	omcid_rows_mem_set(NULL, NULL);
}
OMCID_UTEST(t_w874_pool);

/*@ the mapper's pairs: 256 = the largest index space of a map type on the 7.5.1 driver (gpix < 256, 256 meters) — the 129th
 * GEM IWTP / GEM CTP / meter used to be refused by the 128-pair cap */
static void t_w874_map(void)
{
	static struct mib mib;
	static struct cap cap;
	struct omci_ctx ctx;
	u32 ok = 0, okq = 0, okm = 0, v = 0;
	mib_init(&mib);
	cap_ctx(&ctx, &mib, &cap);
	for (u32 g = 0; g < 256; g++) {
		ok += omci_map_explicit(&ctx, OMCI_MAP_GEMITP_GPIX, 0x1000 + g, g) == OMCI_API_SUCCESS;
		okq += omci_qos_map_explicit(&ctx, QOS_MAP_GEMCTP, 0x2000 + g, (0x0100u + g) << 16 | g) == OMCI_API_SUCCESS;
		okm += omci_map_explicit(&ctx, OMCI_MAP_BP_INGRESS_METER, 0x3000 + g, 2u * g) == OMCI_API_SUCCESS;
	}
	expect(ok == 256 && omci_map_index_get(&ctx, OMCI_MAP_GEMITP_GPIX, 0x1000 + 255, &v) == 0 && v == 255,
	       "w874 map: 256 GEM IWTP -> gpix pairs (one per gpix the driver has; the 129th was refused)");
	expect(okq == 256, "w874 map: 256 GEM CTP pairs");
	expect(okm == 256, "w874 map: 256 bridge-port meter pairs (the driver's 256 meters)");
	for (u32 k = 0; k < 40; k++)
		(void)omci_api_multicast_gem_interworking_tp_update(&ctx, (u16)(0x0500 + k), (u16)(0x0200 + k));
	expect(omci_mcast_map22_get(0x0500 + 39, &v) == 0 && v == 0x0200 + 39,
	       "w874 map: map 22 holds the 40th multicast IWTP (the cap was 32)");
}
OMCID_UTEST(t_w874_map);
